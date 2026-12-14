//! Single-viewer bridge. Only authenticated encrypted HEVC sessions acquire video.
mod input;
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
        atomic::{AtomicBool, Ordering},
    },
    thread::{self, JoinHandle},
    time::{Duration, Instant},
};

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
    child: Child,
    qhd: Arc<AtomicBool>,
    stop: Arc<AtomicBool>,
    video: JoinHandle<()>,
    audio: JoinHandle<()>,
}
impl Drop for Media {
    fn drop(&mut self) {
        self.stop.store(true, Ordering::Release);
        let _ = self.child.kill();
        let _ = self.child.wait();
        for t in [&self.video, &self.audio] {
            while !t.is_finished() {
                thread::sleep(Duration::from_millis(1))
            }
        }
    }
}
fn forward(
    mut pipe: impl Read,
    mut control: impl Write,
    tx: Sender<EncodedFrame>,
    commands: Receiver<EncoderControl>,
    stop: Arc<AtomicBool>,
    qhd: Arc<AtomicBool>,
) -> io::Result<()> {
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
        let mut data = vec![0; len];
        pipe.read_exact(&mut data)?;
        let age = now_us().saturating_sub(us);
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
            qhd.store(h[12] & 2 != 0, Ordering::Relaxed);
            let frame = EncodedFrame {
                data,
                is_key_frame: key,
                frame_index: index,
                capture_ts: Instant::now() - Duration::from_micros(age),
                hdr_metadata: None,
            };
            if tx.try_send(frame).is_err() {
                wait_key = true;
                requested = true
            }
        }
        if requested || (wait_key && index % 15 == 0) {
            control.write_all(b"I")?;
            requested = false
        }
    }
    Ok(())
}
fn spawn_media(server: &ProtocolServer, channels: usize, requested_qhd: bool) -> io::Result<Media> {
    let mut child = Command::new("/usr/bin/python3")
        .args(["-I", "-B", "/run/rm10-moonlight/source.py"])
        .env("RM10_QHD", if requested_qhd { "1" } else { "0" })
        .stdin(Stdio::piped())
        .stdout(Stdio::piped())
        .spawn()?;
    let pipe = child.stdout.take().unwrap();
    let control = child.stdin.take().unwrap();
    let stop = Arc::new(AtomicBool::new(false));
    let (st, tx, cmd) = (
        stop.clone(),
        server.video_frame_sender(),
        server.encoder_control_receiver(),
    );
    let qhd = Arc::new(AtomicBool::new(requested_qhd));
    let native = qhd.clone();
    let video = thread::spawn(move || {
        let r = forward(pipe, control, tx, cmd, st.clone(), native);
        if !st.load(Ordering::Acquire) {
            eprintln!("Source ended: {r:?}")
        }
    });
    // Keep the audio stream alive even on BIOS screens with no audio source.
    let (st, tx) = (stop.clone(), server.audio_frame_sender());
    let audio = thread::spawn(move || {
        let mut tick = Instant::now();
        while !st.load(Ordering::Acquire) {
            let _ = tx.try_send(PcmFrame {
                samples: vec![0.; channels * 480],
                capture_ts: Instant::now(),
            });
            tick += Duration::from_millis(10);
            if tick < Instant::now() {
                tick = Instant::now()
            }
            thread::sleep(tick.saturating_duration_since(Instant::now()));
        }
    });
    Ok(Media {
        qhd,
        child,
        stop,
        video,
        audio,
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
            let _ = ptx.try_send(req.unique_id);
        })),
    };
    let srv = ProtocolServer::start(cfg, opts).expect("GameStream startup failed");
    let events = srv.session_event_receiver();
    let input = srv.input_event_receiver();
    let mut media: Option<Media> = None;
    let mut bridge: Option<input::Bridge> = None;
    let live = env::var("RM10_SOURCE").as_deref() == Ok("hdmi");
    let mut pair = None;
    eprintln!("RM10 listening, HEVC Main 1080p60/1440p60, keyboard + mouse in HDMI mode");
    loop {
        if let Ok(id) = prx.try_recv() {
            pair = Some((id, Instant::now()));
            eprintln!("Waiting for local pairing approval");
        }
        if let Some((id, since)) = &pair {
            if since.elapsed().as_secs() > 45 {
                pair = None
            } else if let Ok(pin) = fs::read_to_string("pin") {
                let _ = fs::remove_file("pin");
                let pin = pin.trim();
                if pin.len() == 4 && pin.bytes().all(|b| b.is_ascii_digit()) {
                    let _ = srv.register_pin(id, pin);
                }
                pair = None;
            }
        }
        if media.as_ref().is_some_and(|m| m.video.is_finished()) {
            drop(bridge.take());
            drop(media.take());
        }
        if let (Some(hid), Some(m)) = (bridge.as_mut(), media.as_ref()) {
            hid.poll(m.qhd.load(Ordering::Relaxed));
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
                    && matches!(
                        (v.width, v.height, v.fps),
                        (1920, 1080, 60) | (2560, 1440, 60)
                    )
                    && v.chroma_sampling_type == VideoChromaSampling::Yuv420
                    && v.dynamic_range == VideoDynamicRange::Sdr
                    && v.encrypt_video
                {
                    match spawn_media(&srv, a.audio_config.channels as usize, v.width == 2560) {
                        Ok(m) => {
                            media = Some(m);
                            if live {
                                bridge = Some(input::Bridge::new(v.width == 2560));
                            }
                        }
                        Err(e) => eprintln!("Cannot start source: {e}"),
                    }
                } else {
                    eprintln!("Choose HEVC SDR 1080p60 or 1440p60 with encryption enabled")
                }
            }
            Ok(SessionEvent::Stopped) => {
                drop(bridge.take());
                drop(media.take());
                for _ in input.try_iter().take(1024) {}
                eprintln!("Session ended");
            }
            Err(_) => break,
            _ => {}
        }
    }
}
