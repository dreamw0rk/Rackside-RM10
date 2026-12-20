//! Single-viewer bridge. Only authenticated encrypted HEVC sessions acquire video.
mod direct;
mod hdmi_audio;
mod input;
mod screen;
use crossbeam_channel::{Receiver, Sender};
use mooncrater::protocol::{
    config::Config,
    server::{CODEC_HEVC, ProtocolServer, ServerOptions},
};
use mooncrater::{
    EncodedFrame, EncoderControl, PcmFrame, SessionEvent, VideoChromaSampling, VideoDynamicRange,
    VideoFormat,
};
use std::{
    env, fs,
    io::{self, Read, Write},
    net::Ipv4Addr,
    process::{Child, Command, Stdio},
    sync::{
        Arc,
        atomic::{AtomicBool, AtomicU8, Ordering},
    },
    thread::{self, JoinHandle},
    time::{Duration, Instant},
};

// Local header mode index, shared with source.py.
const SIZES: [(u32, u32); 5] = [(1920, 1080), (2560, 1440), (2304, 1440), (1920, 1200), (3440, 1440)];
fn now_us() -> u64 {
    let mut ts = libc::timespec {
        tv_sec: 0,
        tv_nsec: 0,
    };
    // CLOCK_MONOTONIC is shared with Python and the capture worker on this board.
    assert_eq!(
        unsafe { libc::clock_gettime(libc::CLOCK_MONOTONIC, &mut ts) },
        0
    );
    ts.tv_sec as u64 * 1_000_000 + ts.tv_nsec as u64 / 1000
}
struct Media {
    child: Option<Child>,
    mode: Arc<AtomicU8>,
    stop: Arc<AtomicBool>,
    video: Option<JoinHandle<()>>,
    audio: Option<JoinHandle<()>>,
}
impl Drop for Media {
    fn drop(&mut self) {
        self.stop.store(true, Ordering::Release);
        if let Some(child) = self.child.as_mut() {
            let _ = child.kill();
            let _ = child.wait();
        }
        if let Some(t) = self.video.take() {
            let _ = t.join();
        }
        if let Some(t) = self.audio.take() {
            let _ = t.join();
        }
    }
}
fn read_au(pipe: &mut impl Read, len: usize) -> io::Result<Vec<u8>> {
    let mut data = mooncrater::rm10::AU.take(len);
    let got = Read::by_ref(pipe).take(len as u64).read_to_end(&mut data)?;
    if got != len {
        mooncrater::rm10::AU.put(data);
        return Err(io::Error::new(
            io::ErrorKind::UnexpectedEof,
            "short AU read",
        ));
    }
    Ok(data)
}
fn forward(
    mut pipe: impl Read,
    mut control: impl Write,
    tx: Sender<EncodedFrame>,
    commands: Receiver<EncoderControl>,
    stop: Arc<AtomicBool>,
    mode: Arc<AtomicU8>,
) -> io::Result<()> {
    let mut timing = if std::path::Path::new("live-timing").is_file() {
        fs::File::create_new("live.ingress").ok()
    } else {
        None
    };
    let mut index = 0;
    let mut wait_key = true;
    let mut requested = false;
    while !stop.load(Ordering::Acquire) {
        let mut h = [0; 13];
        pipe.read_exact(&mut h)?;
        let len = u32::from_le_bytes(h[0..4].try_into().unwrap()) as usize;
        if !(5..=8 << 20).contains(&len) {
            return Err(io::Error::other("bad AU"));
        }
        let us = u64::from_le_bytes(h[4..12].try_into().unwrap());
        let key = h[12] & 1 != 0;
        let partial = h[12] & 0x80 != 0;
        let geometry = (h[12] & 15) >> 1;
        if geometry as usize >= SIZES.len() {
            return Err(io::Error::other("invalid source geometry"));
        }
        if h[12] & 0x70 != 0 || (partial && key) {
            return Err(io::Error::other("unexpected HEVC prefix"));
        }
        let (complete, tail) = if partial {
            let (tx, rx) = crossbeam_channel::bounded(1);
            (Some(tx), Some(rx))
        } else {
            (None, None)
        };
        let data = read_au(&mut pipe, len)?;
        let arrived = now_us();
        let age = arrived.saturating_sub(us);
        index += 1;
        if commands.try_iter().count() > 0 {
            requested = true;
        }
        if key {
            wait_key = false
        }
        if age > 100_000 || tx.len() >= 2 {
            wait_key = true;
            requested = true;
        }
        if !wait_key {
            mode.store(geometry, Ordering::Relaxed);
            let frame = EncodedFrame {
                data,
                rm10_tail: tail,
                rm10_capture_us: us,
                is_key_frame: key,
                frame_index: index,
                capture_ts: Instant::now() - Duration::from_micros(age),
                hdr_metadata: None,
            };
            if tx.try_send(frame).is_err() {
                wait_key = true;
                requested = true
            }
        } else {
            mooncrater::rm10::AU.put(data);
        }
        if let Some(file) = &mut timing {
            if index <= 75000 {
                let _ = writeln!(file, "{us} {arrived}");
            }
        }
        // Consume the rest even if the prefix was dropped. Each frame owns
        // its own bounded channel so a stale suffix can never join another AU.
        if let Some(complete) = complete {
            let mut end = [0; 13];
            pipe.read_exact(&mut end)?;
            let n = u32::from_le_bytes(end[..4].try_into().unwrap()) as usize;
            if end[4..12] != h[4..12] || end[12] != (h[12] ^ 0xc0) || n > (8 << 20) - len {
                return Err(io::Error::other("invalid HEVC continuation"));
            }
            if n == 0 {
                wait_key = true;
                control.write_all(b"I")?;
                requested = false;
                continue;
            }
            let bytes = read_au(&mut pipe, n)?;
            if complete.try_send(bytes).is_err() && !wait_key {
                wait_key = true;
                requested = true;
            }
        }
        if requested || (wait_key && index % 15 == 0) {
            control.write_all(b"I")?;
            requested = false
        }
    }
    Ok(())
}
fn target_kbps(bps: usize) -> usize {
    match bps / 1000 {
        0 => 20000,
        kbps => kbps.clamp(1000, 60000),
    }
}
#[cfg(test)]
#[test]
fn negotiated_rate() {
    for (bps, kbps) in [
        (0, 20000),
        (500000, 1000),
        (20000000, 20000),
        (40000000, 40000),
        (60000000, 60000),
        (90000000, 60000),
    ] {
        assert_eq!(target_kbps(bps), kbps);
    }
}
fn spawn_media(
    server: &ProtocolServer,
    channels: usize,
    audio_requested: bool,
    requested_mode: u8,
    kbps: usize,
) -> io::Result<Media> {
    let stop = Arc::new(AtomicBool::new(false));
    let (st, tx, cmd) = (
        stop.clone(),
        server.video_frame_sender(),
        server.encoder_control_receiver(),
    );
    let mode = Arc::new(AtomicU8::new(requested_mode));
    let native = mode.clone();
    let (child, video) = if env::var("RM10_SOURCE").as_deref() == Ok("hdmi")
        && env::var("RM10_VIDEO").as_deref() == Ok("direct")
        && !std::path::Path::new("live-python").is_file()
    {
        let worker = thread::spawn(move || {
            let r = direct::run(kbps, tx, cmd, st.clone(), native);
            if !st.load(Ordering::Acquire) {
                eprintln!("Direct MPP ended: {r:?}");
            }
        });
        (None, worker)
    } else {
        let mut child = Command::new("/usr/bin/python3")
            .args(["-I", "-B", "/run/rm10-moonlight/source.py"])
            .env("RM10_KBPS", kbps.to_string())
            .env("RM10_FIXTURE_MODE", requested_mode.to_string())
            .stdin(Stdio::piped())
            .stdout(Stdio::piped())
            .spawn()?;
        let pipe = child.stdout.take().unwrap();
        let control = child.stdin.take().unwrap();
        let worker = thread::spawn(move || {
            let r = forward(pipe, control, tx, cmd, st.clone(), native);
            if !st.load(Ordering::Acquire) {
                eprintln!("Source ended: {r:?}")
            }
        });
        (Some(child), worker)
    };
    // Keep the audio stream alive even on BIOS screens with no audio source.
    let (st, tx) = (stop.clone(), server.audio_frame_sender());
    let audio = thread::spawn(move || {
        let mut capture = hdmi_audio::Capture::new(audio_requested);
        let mut tick = Instant::now();
        while !st.load(Ordering::Acquire) {
            let _ = tx.try_send(PcmFrame {
                samples: capture.frame(channels),
                capture_ts: Instant::now(),
            });
            if capture.is_live() {
                tick = Instant::now();
            } else {
                tick += Duration::from_millis(10);
                if tick < Instant::now() {
                    tick = Instant::now()
                }
                thread::sleep(tick.saturating_duration_since(Instant::now()));
            }
        }
    });
    Ok(Media {
        mode,
        child,
        stop,
        video: Some(video),
        audio: Some(audio),
    })
}
fn main() {
    tracing_subscriber::fmt()
        .with_max_level(tracing_subscriber::filter::LevelFilter::WARN)
        .without_time()
        .with_ansi(false)
        .init();
    let bind: Ipv4Addr = env::var("RM10_BIND").unwrap().parse().unwrap();
    let peer: Ipv4Addr = env::var("RM10_PEER").unwrap().parse().unwrap();
    assert!(bind.is_private() && peer.is_private() && bind != peer);
    let mut cfg = Config::default();
    cfg.name = "Rackside RM10".into();
    cfg.address = bind.to_string();
    cfg.applications[0].title = "RM10 HDMI".into();
    cfg.stream.video.encrypt = true;
    cfg.stream.video.fec_percentage = 10;
    let (ptx, prx) = crossbeam_channel::bounded(2);
    let opts = ServerOptions {
        supported_codecs: Some(CODEC_HEVC),
        hdr_supported: false,
        pairing_callback: Some(Arc::new(move |req| {
            let ip = req.client_ip.map(|ip| ip.to_string()).unwrap_or_default();
            let _ = ptx.try_send((req.unique_id, ip));
        })),
    };
    let srv = ProtocolServer::start(cfg, opts).expect("GameStream startup failed");
    let events = srv.session_event_receiver();
    let input = srv.input_event_receiver();
    let mut media: Option<Media> = None;
    let mut bridge: Option<input::Bridge> = None;
    let live = env::var("RM10_SOURCE").as_deref() == Ok("hdmi");
    // Aggregate transport timings only for generated video. Never open a log
    // or subscribe to frame stats in a live HDMI session.
    let mut stats = (!live).then(|| srv.session_manager().bench_stats_receiver());
    let mut log = None::<fs::File>;
    let mut pair: Option<(u32, String, String, Instant, u64)> = None;
    let mut pair_seq: u32 = 0;
    let mut last_consumed_seq: u32 = 0;
    let mut active_dims: (u32, u32, u32) = (0, 0, 0);
    let mut last_status_write = Instant::now() - Duration::from_secs(2);
    let status_path = std::path::Path::new(screen::STATUS_FILE);
    let publish_status = |active_dims: (u32, u32, u32),
                          has_media: bool,
                          pair: &Option<(u32, String, String, Instant, u64)>| {
        let (pseq, pid, pip, pexp) = match pair {
            Some((seq, id, ip, _, exp)) => (*seq, id.clone(), ip.clone(), *exp),
            None => (0, String::new(), String::new(), 0),
        };
        let snap = screen::StatusSnapshot {
            active: has_media,
            width: if has_media { active_dims.0 } else { 0 },
            height: if has_media { active_dims.1 } else { 0 },
            fps: if has_media { active_dims.2 } else { 0 },
            kbps: if has_media {
                mooncrater::rm10::TARGET_KBPS.load(Ordering::Acquire)
            } else {
                0
            },
            rtt_ms: if has_media {
                mooncrater::rm10::LINK_RTT_MS.load(Ordering::Acquire)
            } else {
                0
            },
            gaps: if has_media {
                mooncrater::rm10::LINK_GAPS.load(Ordering::Acquire)
            } else {
                0
            },
            pair_seq: pseq,
            pair_id: pid,
            pair_ip: pip,
            pair_expires: pexp,
        };
        screen::write_status(status_path, &snap);
    };
    publish_status(active_dims, false, &pair);
    eprintln!("RM10 listening, HEVC Main 1080p60/1200p60/1440p60, keyboard + mouse in HDMI mode");
    loop {
        if let (Some(stats), Some(file)) = (&mut stats, &mut log) {
            while let Ok(f) = stats.try_recv() {
                let _ = writeln!(
                    file,
                    "{} {} {} {} {} {} {}",
                    f.encoded_bytes,
                    f.channel_wait.as_micros(),
                    f.packetize.as_micros(),
                    f.send.as_micros(),
                    f.total.as_micros(),
                    f.rm10_first.as_micros(),
                    f.rm10_prefix
                );
            }
        }
        if let Ok((id, ip)) = prx.try_recv() {
            pair_seq = pair_seq.wrapping_add(1).max(1);
            let expires = screen::boot_seconds().saturating_add(screen::PAIR_TIMEOUT_S);
            pair = Some((pair_seq, id, ip, Instant::now(), expires));
            publish_status(active_dims, media.is_some(), &pair);
            last_status_write = Instant::now();
            eprintln!("Waiting for local pairing approval");
        }
        if let Some((seq, id, _, since, _)) = &pair {
            if since.elapsed().as_secs() > screen::PAIR_TIMEOUT_S {
                pair = None;
                publish_status(active_dims, media.is_some(), &pair);
                last_status_write = Instant::now();
            } else if let Ok(pin) = fs::read_to_string("pin") {
                let _ = fs::remove_file("pin");
                let pin = pin.trim();
                if pin.len() == 4 && pin.bytes().all(|b| b.is_ascii_digit()) {
                    let _ = srv.register_pin(id, pin);
                }
                last_consumed_seq = *seq;
                pair = None;
                publish_status(active_dims, media.is_some(), &pair);
                last_status_write = Instant::now();
            } else if *seq != last_consumed_seq
                && let Some(pin) = screen::read_screen_pin(std::path::Path::new(screen::PIN_FILE), *seq, id)
            {
                let _ = srv.register_pin(id, &pin);
                last_consumed_seq = *seq;
                pair = None;
                publish_status(active_dims, media.is_some(), &pair);
                last_status_write = Instant::now();
            }
        }
        if media
            .as_ref()
            .is_some_and(|m| m.video.as_ref().is_some_and(|t| t.is_finished()))
        {
            drop(bridge.take());
            drop(media.take());
            active_dims = (0, 0, 0);
            mooncrater::rm10::TARGET_KBPS.store(0, Ordering::Release);
            mooncrater::rm10::LINK_RTT_MS.store(0, Ordering::Release);
            mooncrater::rm10::LINK_GAPS.store(0, Ordering::Release);
            publish_status(active_dims, false, &pair);
            last_status_write = Instant::now();
        }
        if media.is_some() && last_status_write.elapsed() >= Duration::from_secs(1) {
            publish_status(active_dims, true, &pair);
            last_status_write = Instant::now();
        }
        if let (Some(hid), Some(m)) = (bridge.as_mut(), media.as_ref()) {
            hid.poll(SIZES[m.mode.load(Ordering::Relaxed) as usize]);
        }
        // Wake immediately for input. Give teardown priority over queued motion.
        let next = crossbeam_channel::select_biased! {
            recv(events) -> event => event,
            recv(input) -> ev => {
                let Ok(ev)=ev else { break; };
                if let Some(hid)=bridge.as_mut(){hid.event(ev);}
                continue
            },
            default(Duration::from_millis(20)) => continue,
        };
        match next {
            Ok(SessionEvent::StreamsStarted { video: v, audio: a }) => {
                drop(bridge.take());
                drop(media.take());
                for _ in input.try_iter().take(1024) {}
                eprintln!(
                    "Negotiated {:?} {}x{}@{} encrypted={}",
                    v.video_format, v.width, v.height, v.fps, v.encrypt_video
                );
                if v.video_format == VideoFormat::Hevc
                    && v.fps == 60
                    && SIZES.contains(&(v.width, v.height))
                    && v.chroma_sampling_type == VideoChromaSampling::Yuv420
                    && v.dynamic_range == VideoDynamicRange::Sdr
                    && v.encrypt_video
                {
                    let kbps = target_kbps(v.bitrate);
                    mooncrater::rm10::TARGET_KBPS.store(kbps as u32, Ordering::Release);
                    mooncrater::rm10::FRAME_NS.store(
                        if v.width == 3440 {
                            25_000_000
                        } else {
                            16_666_667
                        },
                        Ordering::Release,
                    );
                    mooncrater::rm10::PACKET_SIZE.store(v.packet_size as u32, Ordering::Release);
                    mooncrater::rm10::LINK_RTT_MS.store(0, Ordering::Release);
                    mooncrater::rm10::LINK_GAPS.store(0, Ordering::Release);
                    eprintln!("HEVC target {kbps} kbps");
                    if let Some(rx) = &mut stats {
                        while rx.try_recv().is_ok() {}
                        log = fs::File::create("ingress.log").ok();
                    }
                    match spawn_media(
                        &srv,
                        a.audio_config.channels as usize,
                        hdmi_audio::permitted(
                            env::var("RM10_SOURCE").as_deref() == Ok("hdmi"),
                            a.rm10_audio, a.encrypt_audio, a.audio_config.channels as usize,
                        ),
                        SIZES
                            .iter()
                            .position(|size| *size == (v.width, v.height))
                            .unwrap() as u8,
                        kbps,
                    ) {
                        Ok(m) => {
                            media = Some(m);
                            active_dims = (v.width, v.height, v.fps);
                            publish_status(active_dims, true, &pair);
                            last_status_write = Instant::now();
                            if live {
                                bridge = Some(input::Bridge::new((v.width, v.height)));
                            }
                        }
                        Err(e) => eprintln!("Cannot start source: {e}"),
                    }
                } else {
                    eprintln!("Choose HEVC SDR 1080p60, 1200p60 or 1440p60 with encryption enabled")
                }
            }
            Ok(SessionEvent::Stopped) => {
                drop(bridge.take());
                drop(media.take());
                active_dims = (0, 0, 0);
                mooncrater::rm10::TARGET_KBPS.store(0, Ordering::Release);
                mooncrater::rm10::LINK_RTT_MS.store(0, Ordering::Release);
                mooncrater::rm10::LINK_GAPS.store(0, Ordering::Release);
                publish_status(active_dims, false, &pair);
                last_status_write = Instant::now();
                for _ in input.try_iter().take(1024) {}
                log = None;
                eprintln!("Session ended");
            }
            Err(_) => break,
            _ => {}
        }
    }
}

#[cfg(test)]
mod slice_tests {
    use super::*;

    fn record(pipe: &mut Vec<u8>, flags: u8, timestamp: u64, data: &[u8]) {
        pipe.extend_from_slice(&(data.len() as u32).to_le_bytes());
        pipe.extend_from_slice(&timestamp.to_le_bytes());
        pipe.push(flags);
        pipe.extend_from_slice(data);
    }

    #[test]
    fn only_a_matching_tail_completes_the_access_unit() {
        for case in ["ok", "abort", "wrong_time", "truncated"] {
            let mut pipe = vec![];
            let timestamp = now_us();
            record(&mut pipe, 5, timestamp, b"keyframe");
            record(&mut pipe, 0x84, timestamp, b"prefix");
            if case != "truncated" {
                record(
                    &mut pipe,
                    0x44,
                    timestamp + u64::from(case == "wrong_time"),
                    if case == "abort" { b"" } else { b"tail" },
                );
            }
            let (tx, rx) = crossbeam_channel::bounded(4);
            let (_ctl, commands) = crossbeam_channel::unbounded();
            let mut control = vec![];
            let result = forward(
                pipe.as_slice(),
                &mut control,
                tx,
                commands,
                Arc::new(AtomicBool::new(false)),
                Arc::new(AtomicU8::new(0)),
            );
            assert!(result.is_err()); // the input ends after this single AU
            assert!(rx.try_recv().unwrap().is_key_frame);
            let frame = rx.try_recv().unwrap();
            assert_eq!(frame.data, b"prefix");
            let tail = frame.rm10_tail.unwrap().try_recv();
            if case == "ok" {
                assert_eq!(tail.unwrap(), b"tail");
            } else {
                assert!(tail.is_err());
            }
            if case == "abort" {
                assert_eq!(control, b"I");
            }
        }
    }
}
