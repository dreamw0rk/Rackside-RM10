//! Linux loopback check for message ordering, chunk boundaries and empty input.
//! Only sends deterministic synthetic datagrams to the local process.
#[cfg(any(test, target_os = "linux"))]
#[allow(dead_code)]
#[path = "../transport/mmsg.rs"]
mod mmsg;
#[cfg(target_os = "linux")]
use mooncrater::rm10;
#[cfg(target_os = "linux")]
fn main() {
    use std::net::{Ipv4Addr, SocketAddr};
    use std::os::fd::AsRawFd;
    use std::sync::atomic::Ordering;
    use std::time::Duration;
    use tokio::net::UdpSocket;
    tokio::runtime::Builder::new_current_thread()
        .enable_all()
        .build()
        .unwrap()
        .block_on(async {
            let rx = UdpSocket::bind((Ipv4Addr::LOCALHOST, 0)).await.unwrap();
            let tx = UdpSocket::bind((Ipv4Addr::LOCALHOST, 0)).await.unwrap();
            let SocketAddr::V4(peer) = rx.local_addr().unwrap() else {
                unreachable!()
            };
            let pacer = mmsg::Pacer::new_for_socket(tx.as_raw_fd());
            rm10::TARGET_KBPS.store(60_000, Ordering::Release);
            let mut packet = [0; 1400];
            for group in [1, 8, 16] {
                for count in [0, 1, 7, 32, 33, 67] {
                    let wire: Vec<u8> = (0..count * 161)
                        .map(|i| ((i * 7 + i / 161) % 251) as u8)
                        .collect();
                    let n = mmsg::send(&tx, peer, &wire, 161, group, false, &pacer).await;
                    if group == 1 {
                        assert_eq!(n, 0);
                    }
                    for expected in wire.chunks(161) {
                        let (size, from) =
                            tokio::time::timeout(Duration::from_secs(1), rx.recv_from(&mut packet))
                                .await
                                .unwrap()
                                .unwrap();
                        assert_eq!(from, tx.local_addr().unwrap());
                        assert_eq!(&packet[..size], expected);
                    }
                    assert!(
                        rx.try_recv_from(&mut packet)
                            .is_err_and(|e| e.kind() == std::io::ErrorKind::WouldBlock)
                    );
                }
            }
            // A short tail must follow its paced prefix even when the
            // link recovers between batches and the tail bypasses pacing.
            for (gaps, tail) in [(0, 10), (3, 3), (3, 10)] {
                let wire: Vec<u8> = (0..60 + tail)
                    .flat_map(|n| std::iter::repeat_n(n as u8, 1248))
                    .collect();
                let (a, b) = wire.split_at(60 * 1248);
                rm10::LINK_GAPS.store(gaps, Ordering::Release);
                assert_eq!(mmsg::send(&tx, peer, a, 1248, 52, true, &pacer).await, 0);
                rm10::LINK_GAPS.store(0, Ordering::Release);
                assert_eq!(mmsg::send(&tx, peer, b, 1248, 52, false, &pacer).await, 0);
                for expected in wire.chunks_exact(1248) {
                    let (len, from) = tokio::time::timeout(
                        Duration::from_secs(1), rx.recv_from(&mut packet),
                    ).await.unwrap().unwrap();
                    assert_eq!(from, tx.local_addr().unwrap());
                    assert_eq!(&packet[..len], expected);
                }
            }
            println!("Loopback ordering OK, TXTIME active: {}", pacer.use_txtime());
        });
}
#[cfg(not(target_os = "linux"))]
fn main() {
    eprintln!("Requires Linux sendmmsg");
}
