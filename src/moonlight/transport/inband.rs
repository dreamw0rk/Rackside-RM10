//! In-band mTLS endpoints for adaptive bitrate and opt-in board control.
//! Pure parsing/validation/exchange helpers have no HTTP deps so they run under
//! standalone `rustc --test` on macOS as well as inside `mooncrater`.
use std::collections::HashMap;
use std::fs;
use std::io;
use std::os::unix::fs::MetadataExt;
use std::os::unix::net::UnixDatagram;
use std::path::Path;
use std::time::Duration;

pub(crate) const RATE_V2: u32 = 0x505a_2100;
const BOARD_ENABLE_PATH: &str = "/userdata/system/rm10-hevc/inband-control";
const BOARD_CTL_SOCK: &str = "/run/rm10-hevc/ctl.sock";
const VALID_MODES: [&str; 5] = ["2304x1440", "1920x1200", "2560x1440", "1920x1080", "3440x1440"];

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub(crate) struct RateQuery {
    pub generation: u64,
    pub kbps: u32,
    pub level: u32,
    pub rtt_ms: Option<u32>,
    pub jitter_ms: Option<u32>,
    pub gaps: Option<u32>,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub(crate) struct RateAck {
    pub generation: u64,
    pub current: u32,
    pub ceiling: u32,
    pub version: u32,
    pub level: u32,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub(crate) enum RateErr {
    NotFound,
    Timeout,
    Stale,
    InvalidReply,
    Io,
}

pub(crate) fn parse_rate_query(params: &HashMap<String, String>) -> Result<RateQuery, &'static str> {
    fn parse_opt<T: std::str::FromStr>(
        params: &HashMap<String, String>,
        key: &str,
    ) -> Result<Option<T>, &'static str> {
        match params.get(key) {
            None => Ok(None),
            Some(v) if v.is_empty() => Ok(None),
            Some(v) => v.parse::<T>().map(Some).map_err(|_| "invalid parameter"),
        }
    }
    let generation = parse_opt::<u64>(params, "gen")?.unwrap_or(0);
    let kbps = parse_opt::<u32>(params, "kbps")?.unwrap_or(0);
    let level = parse_opt::<u32>(params, "level")?.unwrap_or(0);
    if level > 2 {
        return Err("invalid level");
    }
    if (kbps == 0) != (generation == 0) {
        return Err("gen and kbps must both be zero or non-zero");
    }
    if kbps != 0 && !(1000..=60000).contains(&kbps) {
        return Err("kbps out of range");
    }
    if generation == 0 && level != 0 {
        return Err("probe requires level 0");
    }
    let rtt_ms = parse_opt::<u32>(params, "rtt")?;
    let jitter_ms = parse_opt::<u32>(params, "jitter")?;
    let gaps = parse_opt::<u32>(params, "gaps")?;
    Ok(RateQuery {
        generation,
        kbps,
        level,
        rtt_ms,
        jitter_ms,
        gaps,
    })
}

pub(crate) fn format_rate_json(ack: RateAck, pacing_kbps: u32) -> String {
    format!(
        "{{\"v\":{},\"gen\":\"{}\",\"current\":{},\"ceiling\":{},\"level\":{},\"pacing_kbps\":{}}}",
        ack.version, ack.generation, ack.current, ack.ceiling, ack.level, pacing_kbps
    )
}

pub(crate) fn validate_board_action(
    route: &str,
    params: &HashMap<String, String>,
) -> Result<String, &'static str> {
    match route {
        "/rm10/board/status" => Ok("status".to_string()),
        "/rm10/board/rgb" => match params.get("mode").map(String::as_str) {
            Some("hd") => Ok("start444".to_string()),
            Some("wide") => Ok("start444wide".to_string()),
            _ => Err("invalid rgb mode"),
        },
        "/rm10/board/video" => {
            let action = params.get("action").map(String::as_str).ok_or("missing action")?;
            let parts: Vec<&str> = action.split('.').collect();
            if parts.len() != 9 || parts[0] != "video" || !VALID_MODES.contains(&parts[1]) {
                return Err("invalid video action");
            }
            for field in &parts[2..] {
                let value: u32 = field.parse().map_err(|_| "invalid video field")?;
                if value > 10_000 {
                    return Err("video field out of range");
                }
            }
            Ok(action.to_string())
        }
        _ => Err("unknown route"),
    }
}

#[cfg(target_os = "linux")]
fn bind_client_dgram(_state_dir: &Path) -> io::Result<(UnixDatagram, Option<std::path::PathBuf>)> {
    use std::os::fd::FromRawFd;
    // SAFETY: valid AF_UNIX SOCK_DGRAM SOCK_CLOEXEC socket bound with addrlen=2
    // so the kernel assigns a 6-byte abstract autobind address matching live-rate.h.
    unsafe {
        let fd = libc::socket(libc::AF_UNIX, libc::SOCK_DGRAM | libc::SOCK_CLOEXEC, 0);
        if fd < 0 {
            return Err(io::Error::last_os_error());
        }
        let addr = libc::sockaddr_un {
            sun_family: libc::AF_UNIX as _,
            sun_path: [0; 108],
        };
        let addrlen = std::mem::size_of::<libc::sa_family_t>() as libc::socklen_t;
        if libc::bind(fd, std::ptr::addr_of!(addr).cast(), addrlen) != 0 {
            let err = io::Error::last_os_error();
            libc::close(fd);
            return Err(err);
        }
        Ok((UnixDatagram::from_raw_fd(fd), None))
    }
}

#[cfg(not(target_os = "linux"))]
fn bind_client_dgram(state_dir: &Path) -> io::Result<(UnixDatagram, Option<std::path::PathBuf>)> {
    let stamp = std::time::SystemTime::now()
        .duration_since(std::time::UNIX_EPOCH)
        .map(|d| d.as_nanos())
        .unwrap_or(0);
    let path = state_dir.join(format!(".rate-cli-{}-{stamp}.sock", std::process::id()));
    let sock = UnixDatagram::bind(&path)?;
    Ok((sock, Some(path)))
}

fn parse_rate_reply(buf: &[u8], req: RateQuery, sent_mode: u32) -> Result<RateAck, RateErr> {
    let ack = if buf.len() == 16 && sent_mode == 0 {
        RateAck {
            generation: u64::from_le_bytes(buf[0..8].try_into().unwrap()),
            current: u32::from_le_bytes(buf[8..12].try_into().unwrap()),
            ceiling: u32::from_le_bytes(buf[12..16].try_into().unwrap()),
            version: 1,
            level: 0,
        }
    } else if buf.len() == 24 {
        let version = u32::from_le_bytes(buf[16..20].try_into().unwrap());
        let level = u32::from_le_bytes(buf[20..24].try_into().unwrap());
        if version != 2 || level > 2 {
            return Err(RateErr::InvalidReply);
        }
        RateAck {
            generation: u64::from_le_bytes(buf[0..8].try_into().unwrap()),
            current: u32::from_le_bytes(buf[8..12].try_into().unwrap()),
            ceiling: u32::from_le_bytes(buf[12..16].try_into().unwrap()),
            version,
            level,
        }
    } else {
        return Err(RateErr::InvalidReply);
    };
    let min_current = if ack.level != 0 || ack.ceiling < 10_000 {
        1_000
    } else {
        10_000
    };
    if ack.generation == 0
        || ack.ceiling < 1_000
        || ack.ceiling > 60_000
        || ack.current < min_current
        || ack.current > ack.ceiling
    {
        return Err(RateErr::InvalidReply);
    }
    if req.generation != 0
        && (ack.generation != req.generation
            || ack.current != req.kbps
            || ack.level != req.level)
    {
        return Err(RateErr::InvalidReply);
    }
    Ok(ack)
}

pub(crate) fn exchange_rate_socket(
    state_dir: &Path,
    ino: u64,
    req: RateQuery,
) -> Result<RateAck, RateErr> {
    let target = state_dir.join(format!("rate-{ino}.sock"));
    if !target.exists() {
        return Err(RateErr::NotFound);
    }
    let (sock, cleanup) = bind_client_dgram(state_dir).map_err(|_| RateErr::Io)?;
    let result = (|| {
        sock.connect(&target).map_err(|e| {
            if matches!(e.kind(), io::ErrorKind::NotFound | io::ErrorKind::ConnectionRefused) {
                RateErr::NotFound
            } else {
                RateErr::Io
            }
        })?;
        sock.set_read_timeout(Some(Duration::from_millis(350)))
            .map_err(|_| RateErr::Io)?;
        let send_one = |mode: u32| -> Result<RateAck, RateErr> {
            let mut pkt = [0u8; 16];
            pkt[0..8].copy_from_slice(&req.generation.to_le_bytes());
            pkt[8..12].copy_from_slice(&req.kbps.to_le_bytes());
            pkt[12..16].copy_from_slice(&mode.to_le_bytes());
            sock.send(&pkt).map_err(|e| {
                if matches!(e.kind(), io::ErrorKind::NotFound | io::ErrorKind::ConnectionRefused) {
                    RateErr::NotFound
                } else {
                    RateErr::Io
                }
            })?;
            let mut reply = [0u8; 25];
            let n = sock.recv(&mut reply).map_err(|e| {
                if matches!(e.kind(), io::ErrorKind::WouldBlock | io::ErrorKind::TimedOut) {
                    RateErr::Timeout
                } else {
                    RateErr::Io
                }
            })?;
            parse_rate_reply(&reply[..n], req, mode)
        };
        let mode = RATE_V2 | req.level;
        match send_one(mode) {
            Err(RateErr::Timeout) if req.generation == 0 && req.kbps == 0 => send_one(0),
            other => other,
        }
    })();
    if let Some(path) = cleanup {
        let _ = fs::remove_file(path);
    }
    let ack = result?;
    let lease_ok = fs::symlink_metadata(state_dir.join("hdmi.lease"))
        .is_ok_and(|m| m.file_type().is_file() && m.ino() == ino);
    if !lease_ok {
        return Err(RateErr::Stale);
    }
    Ok(ack)
}

#[cfg(feature = "moonlight")]
fn json_response(status: hyper::StatusCode, body: String) -> hyper::Response<http_body_util::Full<bytes::Bytes>> {
    hyper::Response::builder()
        .status(status)
        .header(hyper::header::CONTENT_TYPE, hyper::header::HeaderValue::from_static("application/json"))
        .header(hyper::header::CACHE_CONTROL, hyper::header::HeaderValue::from_static("no-store"))
        .body(http_body_util::Full::new(bytes::Bytes::from(body)))
        .unwrap()
}

#[cfg(feature = "moonlight")]
pub(super) async fn handle_rate(
    remote: std::net::SocketAddr,
    params: HashMap<String, String>,
) -> hyper::Response<http_body_util::Full<bytes::Bytes>> {
    use hyper::StatusCode;
    use std::sync::atomic::Ordering;
    if !super::rm10_allowed(remote) {
        return json_response(StatusCode::FORBIDDEN, r#"{"error":"not active viewer"}"#.into());
    }
    let req = match parse_rate_query(&params) {
        Ok(q) => q,
        Err(msg) => return json_response(StatusCode::BAD_REQUEST, format!("{{\"error\":\"{msg}\"}}")),
    };
    if let Some(rtt) = req.rtt_ms {
        crate::rm10::LINK_RTT_MS.store(rtt, Ordering::Release);
    }
    if let Some(gaps) = req.gaps {
        crate::rm10::LINK_GAPS.store(gaps, Ordering::Release);
    }
    let mut ino = crate::rm10::LEASE_INO.load(Ordering::Acquire);
    if ino == 0 {
        ino = fs::symlink_metadata("hdmi.lease")
            .ok()
            .filter(|m| m.file_type().is_file())
            .map(|m| m.ino())
            .unwrap_or(0);
    }
    if ino == 0 {
        return json_response(StatusCode::CONFLICT, r#"{"error":"no active lease"}"#.into());
    }
    let res = tokio::task::spawn_blocking(move || exchange_rate_socket(Path::new("."), ino, req))
        .await
        .unwrap_or(Err(RateErr::Io));
    match res {
        Ok(ack) => {
            crate::rm10::TARGET_KBPS.store(ack.current, Ordering::Release);
            let pacing_kbps = ((u64::from(ack.current) * 135) / 100).max(12_000) as u32;
            json_response(StatusCode::OK, format_rate_json(ack, pacing_kbps))
        }
        Err(RateErr::NotFound) => {
            json_response(StatusCode::NOT_FOUND, r#"{"error":"rate socket unavailable"}"#.into())
        }
        Err(RateErr::Stale) => {
            json_response(StatusCode::CONFLICT, r#"{"error":"lease changed"}"#.into())
        }
        Err(RateErr::Timeout) => {
            json_response(StatusCode::GATEWAY_TIMEOUT, r#"{"error":"rate timeout"}"#.into())
        }
        Err(RateErr::InvalidReply | RateErr::Io) => {
            json_response(StatusCode::BAD_GATEWAY, r#"{"error":"rate exchange failed"}"#.into())
        }
    }
}

#[cfg(feature = "moonlight")]
fn ctl_available() -> bool {
    use std::os::unix::fs::FileTypeExt;
    fs::symlink_metadata(BOARD_ENABLE_PATH).is_ok_and(|m| m.file_type().is_file())
        && fs::symlink_metadata(BOARD_CTL_SOCK).is_ok_and(|m| m.file_type().is_socket())
}

#[cfg(feature = "moonlight")]
fn send_ctl(cmd: String, timeout_secs: u64) -> Result<(u16, String), io::Error> {
    use std::io::{BufRead, BufReader, Read, Write};
    use std::os::unix::net::UnixStream;
    let mut stream = UnixStream::connect(BOARD_CTL_SOCK)?;
    stream.set_read_timeout(Some(Duration::from_secs(timeout_secs)))?;
    stream.set_write_timeout(Some(Duration::from_secs(5)))?;
    stream.write_all(cmd.as_bytes())?;
    stream.write_all(b"\n")?;
    let mut line = String::new();
    let mut reader = BufReader::new(stream).take(8192);
    reader.read_line(&mut line)?;
    let trimmed = line.trim_end_matches(&['\r', '\n'][..]);
    let (code_s, rest) = trimmed.split_once(' ').unwrap_or((trimmed, "{}"));
    let code = code_s.parse::<u16>().unwrap_or(502);
    Ok((code, rest.to_string()))
}

#[cfg(feature = "moonlight")]
pub(super) async fn handle_board(
    route: &str,
    params: HashMap<String, String>,
) -> hyper::Response<http_body_util::Full<bytes::Bytes>> {
    use hyper::StatusCode;
    use std::sync::atomic::Ordering;
    let cmd = match validate_board_action(route, &params) {
        Ok(c) => c,
        Err(msg) => return json_response(StatusCode::BAD_REQUEST, format!("{{\"error\":\"{msg}\"}}")),
    };
    if !ctl_available() {
        return json_response(StatusCode::NOT_FOUND, r#"{"error":"in-band control disabled"}"#.into());
    }
    let mutating = cmd != "status";
    if mutating
        && (crate::rm10::LEASE_INO.load(Ordering::Acquire) != 0 || Path::new("hdmi.lease").exists())
    {
        return json_response(StatusCode::CONFLICT, r#"{"error":"active session"}"#.into());
    }
    let timeout_secs = if cmd == "status" { 12 } else { 150 };
    let res = tokio::task::spawn_blocking(move || send_ctl(cmd, timeout_secs)).await;
    match res {
        Ok(Ok((200, body))) => json_response(StatusCode::OK, body),
        Ok(Ok((code, msg))) => {
            let status = StatusCode::from_u16(code).unwrap_or(StatusCode::BAD_GATEWAY);
            let escaped = msg.replace('\\', "\\\\").replace('"', "\\\"");
            json_response(status, format!("{{\"error\":\"{escaped}\"}}"))
        }
        Ok(Err(e)) if matches!(e.kind(), io::ErrorKind::TimedOut | io::ErrorKind::WouldBlock) => {
            json_response(StatusCode::GATEWAY_TIMEOUT, r#"{"error":"control timeout"}"#.into())
        }
        Ok(Err(e)) if e.kind() == io::ErrorKind::NotFound => {
            json_response(StatusCode::NOT_FOUND, r#"{"error":"in-band control unavailable"}"#.into())
        }
        _ => json_response(StatusCode::BAD_GATEWAY, r#"{"error":"control helper failed"}"#.into()),
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn map(pairs: &[(&str, &str)]) -> HashMap<String, String> {
        pairs
            .iter()
            .map(|(k, v)| ((*k).to_string(), (*v).to_string()))
            .collect()
    }

    #[test]
    fn parses_rate_queries_and_rejects_invalid() {
        let probe = parse_rate_query(&map(&[])).unwrap();
        assert_eq!((probe.generation, probe.kbps, probe.level), (0, 0, 0));

        let q = parse_rate_query(&map(&[
            ("gen", "18446744073709551615"),
            ("kbps", "25000"),
            ("level", "1"),
            ("rtt", "18"),
            ("jitter", "4"),
            ("gaps", "2"),
        ]))
        .unwrap();
        assert_eq!(q.generation, u64::MAX);
        assert_eq!(q.kbps, 25000);
        assert_eq!(q.level, 1);
        assert_eq!((q.rtt_ms, q.jitter_ms, q.gaps), (Some(18), Some(4), Some(2)));

        for bad in [
            map(&[("gen", "1"), ("kbps", "0")]),
            map(&[("gen", "0"), ("kbps", "20000")]),
            map(&[("gen", "1"), ("kbps", "999")]),
            map(&[("gen", "1"), ("kbps", "60001")]),
            map(&[("gen", "1"), ("kbps", "20000"), ("level", "3")]),
            map(&[("gen", "0"), ("kbps", "0"), ("level", "1")]),
        ] {
            assert!(parse_rate_query(&bad).is_err(), "expected err for {bad:?}");
        }
    }

    #[test]
    fn formats_64bit_nonce_as_string() {
        let json = format_rate_json(
            RateAck {
                generation: u64::MAX,
                current: 20000,
                ceiling: 60000,
                version: 2,
                level: 1,
            },
            27000,
        );
        assert_eq!(
            json,
            r#"{"v":2,"gen":"18446744073709551615","current":20000,"ceiling":60000,"level":1,"pacing_kbps":27000}"#
        );
    }

    #[test]
    fn validates_board_actions() {
        assert_eq!(validate_board_action("/rm10/board/status", &map(&[])).unwrap(), "status");
        assert_eq!(
            validate_board_action("/rm10/board/rgb", &map(&[("mode", "hd")])).unwrap(),
            "start444"
        );
        assert_eq!(
            validate_board_action("/rm10/board/rgb", &map(&[("mode", "wide")])).unwrap(),
            "start444wide"
        );
        assert_eq!(
            validate_board_action(
                "/rm10/board/video",
                &map(&[("action", "video.2304x1440.1.0.9.20.150.5000.0")])
            )
            .unwrap(),
            "video.2304x1440.1.0.9.20.150.5000.0"
        );
        assert!(validate_board_action("/rm10/board/rgb", &map(&[("mode", "bad")])).is_err());
        assert!(
            validate_board_action(
                "/rm10/board/video",
                &map(&[("action", "video.3840x2160.0.0.9.20.150.5000.0")])
            )
            .is_err()
        );
        assert!(
            validate_board_action(
                "/rm10/board/video",
                &map(&[("action", "video.2304x1440.1.0.9.20.150.5000.10001")])
            )
            .is_err()
        );
        assert!(
            validate_board_action(
                "/rm10/board/video",
                &map(&[("action", "video.2304x1440.1.0.9.20.150.5000")])
            )
            .is_err()
        );
    }

    #[test]
    fn exchanges_with_mock_rate_socket() {
        let dir = std::env::temp_dir().join(format!("inband-test-{}", std::process::id()));
        let _ = fs::remove_dir_all(&dir);
        fs::create_dir_all(&dir).unwrap();
        let lease_path = dir.join("hdmi.lease");
        fs::write(&lease_path, 20000u32.to_le_bytes()).unwrap();
        let ino = fs::symlink_metadata(&lease_path).unwrap().ino();
        let sock_path = dir.join(format!("rate-{ino}.sock"));
        let server = UnixDatagram::bind(&sock_path).unwrap();
        server.set_read_timeout(Some(Duration::from_secs(2))).unwrap();
        let worker = std::thread::spawn(move || {
            let mut req = [0u8; 16];
            let (n, peer) = server.recv_from(&mut req).unwrap();
            assert_eq!(n, 16);
            assert_eq!(u32::from_le_bytes(req[12..16].try_into().unwrap()), RATE_V2 | 1);
            let mut ack = [0u8; 24];
            ack[0..8].copy_from_slice(&0x1234_5678_9abc_def0u64.to_le_bytes());
            ack[8..12].copy_from_slice(&15000u32.to_le_bytes());
            ack[12..16].copy_from_slice(&60000u32.to_le_bytes());
            ack[16..20].copy_from_slice(&2u32.to_le_bytes());
            ack[20..24].copy_from_slice(&1u32.to_le_bytes());
            server.send_to_addr(&ack, &peer).unwrap();
        });
        let ack = exchange_rate_socket(
            &dir,
            ino,
            RateQuery {
                generation: 0x1234_5678_9abc_def0,
                kbps: 15000,
                level: 1,
                rtt_ms: None,
                jitter_ms: None,
                gaps: None,
            },
        )
        .unwrap();
        worker.join().unwrap();
        assert_eq!(ack.generation, 0x1234_5678_9abc_def0);
        assert_eq!((ack.current, ack.ceiling, ack.version, ack.level), (15000, 60000, 2, 1));
        assert_eq!(
            exchange_rate_socket(
                &dir,
                ino + 1,
                RateQuery {
                    generation: 0,
                    kbps: 0,
                    level: 0,
                    rtt_ms: None,
                    jitter_ms: None,
                    gaps: None,
                },
            )
            .unwrap_err(),
            RateErr::NotFound
        );
        let _ = fs::remove_dir_all(&dir);
    }
}
