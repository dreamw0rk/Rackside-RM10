//! Offline, deterministic wire image for comparison with the pinned packetizer.
use mooncrater::protocol::session::{SessionKeyData, stream::video::packetizer::Packetizer};
use std::io::{self, Write};
use tokio::sync::watch;
fn main() {
    let bytes: Vec<u8> = (0..720000usize)
        .map(|i| ((i * 239) ^ (i >> 9)) as u8)
        .collect();
    let mut out = io::stdout().lock();
    for (crypto, pct, min) in [(true, 10, 2), (false, 10, 2), (true, 0, 0), (true, 20, 1)] {
        let (_tx, rx) = watch::channel(SessionKeyData {
            remote_input_key: vec![0x38; 16],
            remote_input_key_id: 1,
        });
        let mut p = Packetizer::new(crypto, rx);
        let mut seq = 65530;
        for (n, size) in [
            64000usize, 5, 1399, 1401, 17777, 300000, 720000, 120, 42000, 220000, 1, 4096,
        ]
        .into_iter()
        .enumerate()
        {
            let packets = p
                .packetize(
                    &bytes[..size],
                    n % 3 == 0,
                    if n % 2 == 1 { 1392 } else { 1025 },
                    min,
                    pct,
                    n as u32 + 1,
                    &mut seq,
                    1500 * n as u32,
                    43,
                )
                .unwrap();
            out.write_all(&seq.to_le_bytes()).unwrap();
            out.write_all(&(packets.as_bytes().len() as u64).to_le_bytes())
                .unwrap();
            out.write_all(packets.as_bytes()).unwrap();
        }
    }
}
