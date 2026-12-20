//! Status snapshot and pairing PIN reader shared with the RM10 front screen.
use std::{
    fs::{self, OpenOptions},
    io::Write,
    path::Path,
};

#[cfg(unix)]
use std::os::unix::fs::{OpenOptionsExt, PermissionsExt};

pub const STATUS_FILE: &str = "screen.json";
pub const PIN_FILE: &str = "/run/rm10-screen/ml-pin";
pub const PAIR_TIMEOUT_S: u64 = 45;

#[derive(Clone, Debug, Default, PartialEq, Eq)]
pub struct StatusSnapshot {
    pub active: bool,
    pub width: u32,
    pub height: u32,
    pub fps: u32,
    pub kbps: u32,
    pub rtt_ms: u32,
    pub gaps: u32,
    pub pair_seq: u32,
    pub pair_id: String,
    pub pair_ip: String,
    pub pair_expires: u64,
}

#[cfg(target_os = "linux")]
pub fn boot_seconds() -> u64 {
    let mut ts = libc::timespec {
        tv_sec: 0,
        tv_nsec: 0,
    };
    if unsafe { libc::clock_gettime(libc::CLOCK_BOOTTIME, &mut ts) } == 0 && ts.tv_sec >= 0 {
        ts.tv_sec as u64
    } else {
        0
    }
}

#[cfg(not(target_os = "linux"))]
pub fn boot_seconds() -> u64 {
    0
}

fn sanitize_id(raw: &str) -> String {
    raw.bytes()
        .filter(|b| b.is_ascii_alphanumeric() || *b == b'-' || *b == b'_')
        .take(32)
        .map(char::from)
        .collect()
}

fn sanitize_ip(raw: &str) -> String {
    raw.bytes()
        .filter(|b| b.is_ascii_hexdigit() || *b == b'.' || *b == b':')
        .take(45)
        .map(char::from)
        .collect()
}

pub fn format_status_json(s: &StatusSnapshot) -> String {
    let (pair_seq, pair_id, pair_ip, pair_expires) = if s.pair_seq > 0 {
        let id = sanitize_id(&s.pair_id);
        if id.is_empty() {
            (0, String::new(), String::new(), 0)
        } else {
            (s.pair_seq, id, sanitize_ip(&s.pair_ip), s.pair_expires)
        }
    } else {
        (0, String::new(), String::new(), 0)
    };
    format!(
        "{{\"running\":true,\"active\":{},\"width\":{},\"height\":{},\"fps\":{},\"kbps\":{},\"rtt_ms\":{},\"gaps\":{},\"pair_seq\":{},\"pair_id\":\"{}\",\"pair_ip\":\"{}\",\"pair_expires\":{}}}\n",
        if s.active { "true" } else { "false" },
        s.width,
        s.height,
        s.fps,
        s.kbps,
        s.rtt_ms,
        s.gaps,
        pair_seq,
        pair_id,
        pair_ip,
        pair_expires,
    )
}

pub fn write_status(path: &Path, s: &StatusSnapshot) {
    let body = format_status_json(s);
    let tmp = path.with_extension("json.tmp");
    let mut opts = OpenOptions::new();
    opts.write(true).create(true).truncate(true);
    #[cfg(unix)]
    opts.mode(0o640);
    let Ok(mut file) = opts.open(&tmp) else {
        return;
    };
    let ok = file.write_all(body.as_bytes()).is_ok();
    #[cfg(unix)]
    let ok = ok && file.set_permissions(fs::Permissions::from_mode(0o640)).is_ok();
    drop(file);
    if ok {
        let _ = fs::rename(&tmp, path);
    } else {
        let _ = fs::remove_file(&tmp);
    }
}

pub fn parse_screen_pin(raw: &str, expected_seq: u32, expected_id: &str) -> Option<String> {
    if expected_seq == 0 || expected_id.is_empty() || raw.len() > 128 {
        return None;
    }
    let line = raw.strip_suffix('\n').unwrap_or(raw);
    if line.contains('\n') || line.contains('\r') {
        return None;
    }
    let mut parts = line.split(' ');
    let seq_str = parts.next()?;
    let id = parts.next()?;
    let pin = parts.next()?;
    if parts.next().is_some() {
        return None;
    }
    let seq = seq_str.parse::<u32>().ok()?;
    if seq != expected_seq || seq_str != seq.to_string() {
        return None;
    }
    if id != expected_id || id != sanitize_id(id) {
        return None;
    }
    if pin.len() == 4 && pin.bytes().all(|b| b.is_ascii_digit()) {
        Some(pin.to_string())
    } else {
        None
    }
}

#[cfg(target_os = "linux")]
pub fn read_screen_pin(path: &Path, expected_seq: u32, expected_id: &str) -> Option<String> {
    use std::ffi::CString;
    use std::io::Read;
    use std::os::unix::ffi::OsStrExt;
    use std::os::unix::fs::MetadataExt;
    use std::os::unix::io::FromRawFd;

    let screen_uid = unsafe {
        let pw = libc::getpwnam(c"rm10-screen".as_ptr());
        if pw.is_null() {
            return None;
        }
        (*pw).pw_uid
    };
    let cpath = CString::new(path.as_os_str().as_bytes()).ok()?;
    let fd = unsafe {
        libc::open(
            cpath.as_ptr(),
            libc::O_RDONLY | libc::O_NOFOLLOW | libc::O_NONBLOCK | libc::O_CLOEXEC,
        )
    };
    if fd < 0 {
        return None;
    }
    let file = unsafe { fs::File::from_raw_fd(fd) };
    let meta = file.metadata().ok()?;
    if !meta.is_file() || meta.uid() != screen_uid || meta.len() == 0 || meta.len() > 128 {
        return None;
    }
    let mut buf = String::new();
    file.take(129).read_to_string(&mut buf).ok()?;
    parse_screen_pin(&buf, expected_seq, expected_id)
}

#[cfg(not(target_os = "linux"))]
pub fn read_screen_pin(_path: &Path, _expected_seq: u32, _expected_id: &str) -> Option<String> {
    None
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn status_json_sanitizes_fields() {
        let s = StatusSnapshot {
            active: true,
            width: 2304,
            height: 1440,
            fps: 60,
            kbps: 40000,
            rtt_ms: 3,
            gaps: 1,
            pair_seq: 7,
            pair_id: "abc\"_12-Z!".into(),
            pair_ip: "192.168.1.50\"x".into(),
            pair_expires: 1234,
        };
        let out = format_status_json(&s);
        assert_eq!(
            out,
            "{\"running\":true,\"active\":true,\"width\":2304,\"height\":1440,\"fps\":60,\"kbps\":40000,\"rtt_ms\":3,\"gaps\":1,\"pair_seq\":7,\"pair_id\":\"abc_12-Z\",\"pair_ip\":\"192.168.1.50\",\"pair_expires\":1234}\n"
        );
    }

    #[test]
    fn screen_pin_validation_is_strict() {
        assert_eq!(
            parse_screen_pin("3 client_1 0429\n", 3, "client_1").as_deref(),
            Some("0429")
        );
        assert_eq!(
            parse_screen_pin("3 client_1 0429", 3, "client_1").as_deref(),
            Some("0429")
        );
        assert!(parse_screen_pin("2 client_1 0429\n", 3, "client_1").is_none());
        assert!(parse_screen_pin("3 other 0429\n", 3, "client_1").is_none());
        assert!(parse_screen_pin("3 client_1 429\n", 3, "client_1").is_none());
        assert!(parse_screen_pin("3 client_1 12345\n", 3, "client_1").is_none());
        assert!(parse_screen_pin("3 client_1 12a4\n", 3, "client_1").is_none());
        assert!(parse_screen_pin("3 client_1 1234 extra\n", 3, "client_1").is_none());
        assert!(parse_screen_pin("03 client_1 1234\n", 3, "client_1").is_none());
        assert!(parse_screen_pin("3 client_1 1234\n\n", 3, "client_1").is_none());
    }
}
