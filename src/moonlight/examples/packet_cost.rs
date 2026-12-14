//! Offline only. Read synthetic HEVC frame sizes, exercise Mooncrater in memory.
//! Use fixed test data so independently built packetizers can be compared.
use mooncrater::protocol::session::{SessionKeyData, stream::video::packetizer::Packetizer};
use std::{
    io::{self, Read},
    time::{Duration, Instant},
};
use tokio::sync::watch;
fn main() {
    let mut input = String::new();
    io::stdin().take(32768).read_to_string(&mut input).unwrap();
    let sizes: Vec<usize> = input
        .split_whitespace()
        .map(|s| s.parse::<usize>().unwrap())
        .collect();
    assert!(
        !sizes.is_empty() && sizes.len() <= 1024 && sizes.iter().all(|n| (32..=256000).contains(n))
    );
    let data: Vec<u8> = (0..256000).map(|i| (i * 31 + 17) as u8).collect();
    let configs = [(true, 10), (true, 0), (false, 10), (false, 0)];
    let mut streams = configs.map(|(enc, fec)| {
        // No device credentials, network or live data.
        let (_tx, rx) = watch::channel(SessionKeyData {
            remote_input_key: vec![0xA5 ^ fec; 16],
            remote_input_key_id: 1,
        });
        (Packetizer::new(enc, rx), 0u32)
    });
    let paced = std::env::args().nth(1).as_deref() == Some("--paced");
    let mut next = Instant::now();
    let mut out = Vec::new();
    for (i, &n) in sizes.iter().chain(&sizes).enumerate() {
        // Simulate a 60 Hz source without catch-up bursts. Only time the
        // encrypted 10% FEC path here. Burst mode rotates all four controls.
        if paced {
            std::thread::sleep(next.saturating_duration_since(Instant::now()));
            next = Instant::now() + Duration::from_micros(16_667);
        }
        for j in 0..if paced { 1 } else { configs.len() } {
            let k = if paced { 0 } else { (i + j) % configs.len() };
            let (enc, fec) = configs[k];
            let (p, seq) = &mut streams[k];
            let start = Instant::now();
            // moonlight-common-c requests 1200 bytes minus a 32-byte prefix.
            let packets = p
                .packetize(
                    &data[..n],
                    false,
                    1168,
                    if fec > 0 { 2 } else { 0 },
                    fec,
                    1 + i as u32,
                    seq,
                    i as u32 * 1500,
                    0,
                )
                .unwrap();
            let ns = start.elapsed().as_nanos();
            if i >= sizes.len() {
                let check = packets.as_bytes().chunks_exact(8).fold(0u64, |v, p| {
                    v.rotate_left(7) ^ u64::from_le_bytes(p.try_into().unwrap())
                });
                out.push((i - sizes.len(), n, enc, fec, ns, check));
            }
        }
    }
    for (i, n, enc, fec, ns, check) in out {
        println!("{i} {n} {} {fec} {ns} {check:016x}", enc as u8);
    }
}
