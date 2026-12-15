//! Linux loopback check for message ordering, chunk boundaries and empty input.
//! Only sends deterministic synthetic datagrams to the local process.
#[cfg(target_os = "linux")]
#[allow(dead_code)]
#[path = "../transport/mmsg.rs"]
mod mmsg;
#[cfg(target_os = "linux")]
fn main() {
    use std::net::{Ipv4Addr, SocketAddr};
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
            let mut packet = [0; 1400];
            for group in [1, 8, 16] {
                for count in [0, 1, 7, 32, 33, 67] {
                    let wire: Vec<u8> = (0..count * 161)
                        .map(|i| ((i * 7 + i / 161) % 251) as u8)
                        .collect();
                    let n = mmsg::send(&tx, peer, &wire, 161, group).await;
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
        });
}
#[cfg(not(target_os = "linux"))]
fn main() {
    eprintln!("Requires Linux sendmmsg");
}
