//! Linux video batching. Only the accepted IPv4 Moonlight peer is used.
//! Each message describes a distinct datagram, or a UDP_SEGMENT superpacket.
use std::{io, net::SocketAddrV4, os::fd::AsRawFd};
use tokio::net::UdpSocket;

#[derive(Clone, Copy, Debug)]
pub(super) enum Mode {
    Gso,
    Datagrams,
    Segments,
}
impl Mode {
    pub(super) fn selected() -> Self {
        match std::env::var("RM10_UDP").as_deref() {
            Ok("gso") => Self::Gso,
            Ok("mmsg") => Self::Datagrams,
            _ => Self::Segments,
        }
    }
}

// msgs, iovecs and the destination live only during a synchronous syscall.
// No pointers are held across an await. Partial progress advances the caller.
fn attempt(
    socket: &UdpSocket,
    peer: SocketAddrV4,
    buf: &[u8],
    stride: usize,
    group: usize,
) -> io::Result<usize> {
    const MAX: usize = 32;
    let chunk = group * stride;
    let count = buf.len().div_ceil(chunk).min(MAX);
    let mut addr = libc::sockaddr_in {
        sin_family: libc::AF_INET as _,
        sin_port: peer.port().to_be(),
        sin_addr: libc::in_addr {
            s_addr: u32::from_ne_bytes(peer.ip().octets()),
        },
        sin_zero: [0; 8],
    };
    // SAFETY: zero is valid for all fields of the Linux C message structs.
    // The kernel copies the input before returning (no MSG_ZEROCOPY).
    unsafe {
        let mut msgs: [libc::mmsghdr; MAX] = std::mem::zeroed();
        let mut vecs: [libc::iovec; MAX] = std::mem::zeroed();
        let mut ctrl = [0usize; 4];
        let space = libc::CMSG_SPACE(2) as usize;
        assert!(space <= std::mem::size_of_val(&ctrl));
        let cmsg = ctrl.as_mut_ptr().cast::<libc::cmsghdr>();
        (*cmsg).cmsg_level = libc::IPPROTO_UDP;
        (*cmsg).cmsg_type = libc::UDP_SEGMENT;
        (*cmsg).cmsg_len = libc::CMSG_LEN(2) as _;
        libc::CMSG_DATA(cmsg)
            .cast::<u16>()
            .write_unaligned(stride as u16);
        for (i, part) in buf.chunks(chunk).take(count).enumerate() {
            vecs[i].iov_base = part.as_ptr().cast_mut().cast();
            vecs[i].iov_len = part.len();
            let hdr = &mut msgs[i].msg_hdr;
            hdr.msg_name = std::ptr::addr_of_mut!(addr).cast();
            hdr.msg_namelen = std::mem::size_of_val(&addr) as _;
            hdr.msg_iov = std::ptr::addr_of_mut!(vecs[i]);
            hdr.msg_iovlen = 1;
            if part.len() > stride {
                hdr.msg_control = cmsg.cast();
                hdr.msg_controllen = space as _;
            }
        }
        let n = libc::sendmmsg(
            socket.as_raw_fd(),
            msgs.as_mut_ptr(),
            count as _,
            libc::MSG_DONTWAIT | libc::MSG_NOSIGNAL,
        );
        if n < 0 {
            return Err(io::Error::last_os_error());
        }
        if n == 0 {
            return Err(io::ErrorKind::WriteZero.into());
        }
        Ok((n as usize * chunk).min(buf.len()))
    }
}

pub(super) async fn send(
    socket: &UdpSocket,
    peer: SocketAddrV4,
    mut buf: &[u8],
    stride: usize,
    mut group: usize,
) -> u32 {
    let mut fallback = 0;
    while !buf.is_empty() {
        let result = socket
            .async_io(tokio::io::Interest::WRITABLE, || {
                attempt(socket, peer, buf, stride, group)
            })
            .await;
        match result {
            Ok(sent) => buf = &buf[sent..],
            Err(e) if e.kind() == io::ErrorKind::Interrupted => continue,
            Err(_) if group > 1 => {
                group = 1;
                fallback += 1;
            }
            Err(e) => {
                tracing::warn!("sendmmsg fallback for unsent tail: {e}");
                for shard in buf.chunks(stride) {
                    if let Err(e) = socket.send_to(shard, peer).await {
                        tracing::warn!("video send failed: {e}");
                    }
                }
                return fallback + 1;
            }
        }
    }
    fallback
}
