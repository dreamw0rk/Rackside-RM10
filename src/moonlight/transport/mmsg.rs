//! Linux video batching and pacing. Only the accepted IPv4 Moonlight peer is used.
//! Each message describes a distinct datagram, or a UDP_SEGMENT superpacket.
use std::sync::atomic::{AtomicBool, AtomicU64, Ordering};
#[cfg(target_os = "linux")]
use std::{io, net::SocketAddrV4, os::fd::{AsRawFd, RawFd}};
#[cfg(target_os = "linux")]
use tokio::net::UdpSocket;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub(crate) enum PaceMode {
    Auto,
    TxTime,
    Soft,
    Off,
}

impl PaceMode {
    pub(crate) fn selected() -> Self {
        match std::env::var("RM10_PACE").as_deref() {
            Ok("txtime") => Self::TxTime,
            Ok("soft") => Self::Soft,
            Ok("off") => Self::Off,
            _ => Self::Auto,
        }
    }
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub(crate) struct PacePlan {
    pub active: bool,
    pub group: usize,
    pub interval_ns: u64,
    pub max_spread_ns: u64,
}

#[allow(clippy::too_many_arguments)]
pub(crate) fn compute_plan(
    bytes: usize,
    stride: usize,
    max_group: usize,
    target_kbps: u32,
    frame_ns: u64,
    is_prefix: bool,
    packet_size: u32,
    rtt_ms: u32,
    gaps: u32,
    mode: PaceMode,
) -> PacePlan {
    let fallback = PacePlan {
        active: false,
        group: max_group.max(1),
        interval_ns: 0,
        max_spread_ns: 0,
    };
    if mode == PaceMode::Off || stride == 0 || bytes <= stride * 4 {
        return fallback;
    }
    if mode == PaceMode::Auto {
        // A large frame alone is not congestion. At 60 Mbps the old
        // 32 KiB trigger delayed a 110-shard refresh by 13 ms.
        let should_pace = packet_size <= 1024
            || target_kbps < 55_000
            || rtt_ms >= 10
            || gaps > 0;
        if !should_pace {
            return fallback;
        }
    }
    let group = max_group.clamp(1, 4);
    let chunk_bytes = group * stride;
    let chunks = bytes.div_ceil(chunk_bytes);
    if chunks <= 1 {
        return fallback;
    }
    let base_bps = if target_kbps > 0 {
        u64::from(target_kbps.clamp(1_000, 60_000)) * 1_000
    } else {
        20_000_000
    };
    let pace_bps = (base_bps * 135 / 100).max(12_000_000);
    let max_spread_ns = if is_prefix {
        6_500_000
    } else {
        (frame_ns * 78 / 100).clamp(10_000_000, 19_500_000)
    };
    let raw_interval = (chunk_bytes as u64)
        .saturating_mul(8)
        .saturating_mul(1_000_000_000)
        / pace_bps;
    let spread_cap = max_spread_ns / ((chunks - 1) as u64);
    PacePlan {
        active: true,
        group,
        interval_ns: raw_interval.min(spread_cap),
        max_spread_ns,
    }
}

#[derive(Clone, Copy)]
struct Schedule {
    first: u64,
    horizon: u64,
    interval: u64,
}

impl Schedule {
    fn slot(self, index: usize) -> u64 {
        self.first
            .saturating_add(self.interval.saturating_mul(index as u64))
            .min(self.horizon)
    }
}

pub(crate) struct Pacer {
    pub(crate) mode: PaceMode,
    next_tx_ns: AtomicU64,
    txtime_ok: AtomicBool,
    horizon_clamps: AtomicU64,
}

impl Pacer {
    #[cfg(any(test, not(target_os = "linux")))]
    pub(crate) fn new(mode: PaceMode, txtime_ok: bool) -> Self {
        Self {
            mode,
            next_tx_ns: AtomicU64::new(0),
            txtime_ok: AtomicBool::new(txtime_ok),
            horizon_clamps: AtomicU64::new(0),
        }
    }

    // The socket has one UDP worker. Compute timestamps speculatively,
    // then advance only for messages accepted by sendmmsg. EAGAIN and
    // partial sends must not leave a hole in the schedule.
    fn schedule(&self, now_ns: u64, interval_ns: u64) -> Schedule {
        Schedule {
            first: self.next_tx_ns.load(Ordering::Acquire).max(now_ns.saturating_add(150_000)),
            horizon: now_ns.saturating_add(20_000_000),
            interval: interval_ns,
        }
    }

    fn accepted(&self, schedule: Schedule, count: usize) {
        if count == 0 {
            return;
        }
        let last = schedule.slot(count - 1);
        if last == schedule.horizon {
            self.horizon_clamps.fetch_add(1, Ordering::Relaxed);
        }
        self.next_tx_ns.store(last.saturating_add(schedule.interval), Ordering::Release);
    }

    fn pending(&self, now_ns: u64) -> bool {
        self.next_tx_ns.load(Ordering::Acquire) > now_ns
    }

    #[cfg(target_os = "linux")]
    pub(crate) fn use_txtime(&self) -> bool {
        self.txtime_ok.load(Ordering::Acquire)
            && matches!(self.mode, PaceMode::Auto | PaceMode::TxTime)
    }

    #[cfg(target_os = "linux")]
    pub(crate) fn new_for_socket(fd: RawFd) -> Self {
        let mode = PaceMode::selected();
        let txtime_ok = match mode {
            PaceMode::TxTime => enable_so_txtime(fd),
            PaceMode::Auto if has_txtime_qdisc() => enable_so_txtime(fd),
            _ => false,
        };
        Self {
            mode,
            next_tx_ns: AtomicU64::new(0),
            txtime_ok: AtomicBool::new(txtime_ok),
            horizon_clamps: AtomicU64::new(0),
        }
    }

    #[cfg(test)]
    pub(crate) fn clamps(&self) -> u64 {
        self.horizon_clamps.load(Ordering::Relaxed)
    }
}

#[cfg(target_os = "linux")]
const SO_TXTIME: libc::c_int = 61;
#[cfg(target_os = "linux")]
const SCM_TXTIME: libc::c_int = 61;

#[cfg(target_os = "linux")]
#[repr(C)]
struct SockTxtime {
    clockid: libc::clockid_t,
    flags: u32,
}

#[cfg(target_os = "linux")]
fn has_txtime_qdisc() -> bool {
    if std::env::var("RM10_QDISC_TXTIME").as_deref() == Ok("1") {
        return true;
    }
    std::process::Command::new("tc")
        .args(["qdisc", "show"])
        .stderr(std::process::Stdio::null())
        .output()
        .ok()
        .filter(|out| out.status.success())
        .is_some_and(|out| {
            let text = String::from_utf8_lossy(&out.stdout);
            text.lines().any(|line| {
                let mut parts = line.split_whitespace();
                matches!(parts.nth(1), Some("fq" | "etf"))
            })
        })
}

#[cfg(target_os = "linux")]
fn enable_so_txtime(fd: RawFd) -> bool {
    let cfg = SockTxtime {
        clockid: libc::CLOCK_MONOTONIC,
        flags: 0,
    };
    // SAFETY: cfg is a valid SockTxtime passed with exact size to setsockopt.
    let rc = unsafe {
        libc::setsockopt(
            fd,
            libc::SOL_SOCKET,
            SO_TXTIME,
            std::ptr::addr_of!(cfg).cast(),
            std::mem::size_of_val(&cfg) as libc::socklen_t,
        )
    };
    rc == 0
}

#[cfg(target_os = "linux")]
fn now_mono_ns() -> u64 {
    let mut ts = libc::timespec {
        tv_sec: 0,
        tv_nsec: 0,
    };
    // SAFETY: ts is a valid writable timespec.
    if unsafe { libc::clock_gettime(libc::CLOCK_MONOTONIC, &mut ts) } != 0 {
        return 0;
    }
    (ts.tv_sec as u64) * 1_000_000_000 + (ts.tv_nsec as u64)
}

#[cfg(target_os = "linux")]
fn sleep_until_ns(target_ns: u64) {
    let ts = libc::timespec {
        tv_sec: (target_ns / 1_000_000_000) as libc::time_t,
        tv_nsec: (target_ns % 1_000_000_000) as libc::c_long,
    };
    // SAFETY: ts is a valid absolute CLOCK_MONOTONIC timespec.
    unsafe {
        let _ = libc::clock_nanosleep(
            libc::CLOCK_MONOTONIC,
            libc::TIMER_ABSTIME,
            &ts,
            std::ptr::null_mut(),
        );
    }
}

#[cfg(target_os = "linux")]
#[derive(Clone, Copy, Debug)]
pub(super) enum Mode {
    Gso,
    Datagrams,
    Segments,
}
#[cfg(target_os = "linux")]
impl Mode {
    pub(super) fn selected() -> Self {
        match std::env::var("RM10_UDP").as_deref() {
            Ok("gso") => Self::Gso,
            Ok("mmsg") => Self::Datagrams,
            _ => Self::Segments,
        }
    }
}

#[cfg(target_os = "linux")]
fn make_sockaddr(peer: SocketAddrV4) -> libc::sockaddr_in {
    libc::sockaddr_in {
        sin_family: libc::AF_INET as _,
        sin_port: peer.port().to_be(),
        sin_addr: libc::in_addr {
            s_addr: u32::from_ne_bytes(peer.ip().octets()),
        },
        sin_zero: [0; 8],
    }
}

// msgs, iovecs and the destination live only during a synchronous syscall.
// No pointers are held across an await. Partial progress advances the caller.
#[cfg(target_os = "linux")]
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
    let mut addr = make_sockaddr(peer);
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

#[cfg(target_os = "linux")]
fn attempt_txtime(
    socket: &UdpSocket,
    peer: SocketAddrV4,
    buf: &[u8],
    stride: usize,
    plan: PacePlan,
    pacer: &Pacer,
) -> io::Result<usize> {
    const MAX: usize = 32;
    let chunk = plan.group * stride;
    let count = buf.len().div_ceil(chunk).min(MAX);
    let mut addr = make_sockaddr(peer);
    let schedule = pacer.schedule(now_mono_ns(), plan.interval_ns);
    // SAFETY: zero is valid for all fields of Linux mmsghdr/iovec/cmsghdr.
    // Each message gets its own control buffer with aligned space for UDP_SEGMENT + SCM_TXTIME.
    unsafe {
        let mut msgs: [libc::mmsghdr; MAX] = std::mem::zeroed();
        let mut vecs: [libc::iovec; MAX] = std::mem::zeroed();
        let mut ctrls: [[usize; 8]; MAX] = [[0; 8]; MAX];
        let seg_space = libc::CMSG_SPACE(2) as usize;
        let tx_space = libc::CMSG_SPACE(8) as usize;
        assert!(seg_space + tx_space <= std::mem::size_of_val(&ctrls[0]));
        for (i, part) in buf.chunks(chunk).take(count).enumerate() {
            let slot = schedule.slot(i);
            let ctrl_ptr = ctrls[i].as_mut_ptr().cast::<u8>();
            let mut offset = 0usize;
            if part.len() > stride {
                let cmsg = ctrl_ptr.add(offset).cast::<libc::cmsghdr>();
                (*cmsg).cmsg_level = libc::IPPROTO_UDP;
                (*cmsg).cmsg_type = libc::UDP_SEGMENT;
                (*cmsg).cmsg_len = libc::CMSG_LEN(2) as _;
                libc::CMSG_DATA(cmsg)
                    .cast::<u16>()
                    .write_unaligned(stride as u16);
                offset += seg_space;
            }
            let cmsg = ctrl_ptr.add(offset).cast::<libc::cmsghdr>();
            (*cmsg).cmsg_level = libc::SOL_SOCKET;
            (*cmsg).cmsg_type = SCM_TXTIME;
            (*cmsg).cmsg_len = libc::CMSG_LEN(8) as _;
            libc::CMSG_DATA(cmsg).cast::<u64>().write_unaligned(slot);
            offset += tx_space;

            vecs[i].iov_base = part.as_ptr().cast_mut().cast();
            vecs[i].iov_len = part.len();
            let hdr = &mut msgs[i].msg_hdr;
            hdr.msg_name = std::ptr::addr_of_mut!(addr).cast();
            hdr.msg_namelen = std::mem::size_of_val(&addr) as _;
            hdr.msg_iov = std::ptr::addr_of_mut!(vecs[i]);
            hdr.msg_iovlen = 1;
            hdr.msg_control = ctrl_ptr.cast();
            hdr.msg_controllen = offset as _;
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
        pacer.accepted(schedule, n as usize);
        Ok((n as usize * chunk).min(buf.len()))
    }
}

#[cfg(target_os = "linux")]
pub(super) async fn send(
    socket: &UdpSocket,
    peer: SocketAddrV4,
    mut buf: &[u8],
    stride: usize,
    mut group: usize,
    is_prefix: bool,
    pacer: &Pacer,
) -> u32 {
    let plan = compute_plan(
        buf.len(),
        stride,
        group,
        crate::rm10::TARGET_KBPS.load(Ordering::Acquire),
        crate::rm10::FRAME_NS.load(Ordering::Acquire),
        is_prefix,
        crate::rm10::PACKET_SIZE.load(Ordering::Acquire),
        crate::rm10::LINK_RTT_MS.load(Ordering::Acquire),
        crate::rm10::LINK_GAPS.load(Ordering::Acquire),
        pacer.mode,
    );
    let mut fallback = 0;
    // An unpaced tail must not pass a prefix already queued in fq.
    // Keep the next departure time, but add no extra spacing for the tail.
    if !plan.active && !(pacer.use_txtime() && pacer.pending(now_mono_ns())) {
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
        return fallback;
    }

    if pacer.use_txtime() {
        while !buf.is_empty() {
            let result = socket
                .async_io(tokio::io::Interest::WRITABLE, || {
                    attempt_txtime(socket, peer, buf, stride, plan, pacer)
                })
                .await;
            match result {
                Ok(sent) => buf = &buf[sent..],
                Err(e) if e.kind() == io::ErrorKind::Interrupted => continue,
                Err(e)
                    if matches!(
                        e.raw_os_error(),
                        Some(libc::EPERM | libc::EINVAL | libc::EOPNOTSUPP)
                    ) =>
                {
                    pacer.txtime_ok.store(false, Ordering::Release);
                    tracing::warn!("SO_TXTIME rejected ({e}), falling back to soft pacing");
                    break;
                }
                Err(e) => {
                    tracing::warn!("txtime sendmmsg fallback: {e}");
                    pacer.txtime_ok.store(false, Ordering::Release);
                    fallback += 1;
                    break;
                }
            }
        }
        if buf.is_empty() {
            return fallback;
        }
    }

    // Wait before the next chunk, including on a switch from TXTIME
    // with a partially accepted batch. A short send never pays twice.
    let mut chunk_group = plan.group;
    while !buf.is_empty() {
        let slot = pacer.next_tx_ns.load(Ordering::Acquire);
        let now = now_mono_ns();
        let wait_ns = slot.saturating_sub(now);
        if wait_ns >= 1_000_000 {
            tokio::time::sleep(std::time::Duration::from_nanos(wait_ns)).await;
        } else if wait_ns >= 100_000 {
            sleep_until_ns(slot);
        }
        let len = (chunk_group * stride).min(buf.len());
        let part = &buf[..len];
        let result = socket
            .async_io(tokio::io::Interest::WRITABLE, || {
                attempt(socket, peer, part, stride, chunk_group)
            })
            .await;
        match result {
            Ok(sent) => {
                buf = &buf[sent..];
                let spacing = plan.interval_ns * chunk_group as u64 / plan.group as u64;
                pacer.next_tx_ns.store(now.max(slot).saturating_add(spacing), Ordering::Release);
            }
            Err(e) if e.kind() == io::ErrorKind::Interrupted => continue,
            Err(_) if chunk_group > 1 => {
                chunk_group = 1;
                fallback += 1;
            }
            Err(e) => {
                tracing::warn!("paced sendmmsg fallback for unsent tail: {e}");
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

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn off_and_small_batches_bypass_pacing() {
        assert!(
            !compute_plan(
                150_000,
                1200,
                16,
                20_000,
                16_666_667,
                false,
                1024,
                30,
                3,
                PaceMode::Off
            )
            .active
        );
        assert!(
            !compute_plan(
                4 * 1200,
                1200,
                16,
                20_000,
                16_666_667,
                false,
                1024,
                30,
                3,
                PaceMode::Soft
            )
            .active
        );
        // Clean gigabit LAN, small P-frame, 60 Mbps, low RTT, zero gaps -> bypass.
        assert!(
            !compute_plan(
                12_000,
                1200,
                16,
                60_000,
                16_666_667,
                false,
                1200,
                2,
                0,
                PaceMode::Auto
            )
            .active
        );
    }

    #[test]
    fn auto_activates_for_vpn_loss_rtt_and_low_rate() {
        for (bytes, kbps, pkt, rtt, gaps) in [
            (12_000, 60_000, 1024, 2, 0),
            (12_000, 40_000, 1200, 2, 0),
            (12_000, 60_000, 1200, 10, 0),
            (12_000, 60_000, 1200, 2, 1),
            (48_000, 0, 1200, 2, 0),
        ] {
            let plan = compute_plan(
                bytes,
                1200,
                16,
                kbps,
                16_666_667,
                false,
                pkt,
                rtt,
                gaps,
                PaceMode::Auto,
            );
            assert!(
                plan.active,
                "expected pacing for {:?}",
                (bytes, kbps, pkt, rtt, gaps)
            );
            assert_eq!(plan.group, 4);
        }
    }

    #[test]
    fn spread_caps_respect_prefix_60hz_and_40hz() {
        let prefix = compute_plan(
            150_000,
            1200,
            16,
            10_000,
            16_666_667,
            true,
            1024,
            20,
            0,
            PaceMode::TxTime,
        );
        let chunks = 150_000usize.div_ceil(prefix.group * 1200);
        assert_eq!(prefix.max_spread_ns, 6_500_000);
        assert!(prefix.interval_ns * (chunks - 1) as u64 <= 6_500_000);

        let full60 = compute_plan(
            150_000,
            1200,
            16,
            10_000,
            16_666_667,
            false,
            1024,
            20,
            0,
            PaceMode::TxTime,
        );
        assert_eq!(full60.max_spread_ns, 13_000_000);
        assert!(full60.interval_ns * (chunks - 1) as u64 <= 13_000_000);

        let full40 = compute_plan(
            150_000,
            1200,
            16,
            10_000,
            25_000_000,
            false,
            1024,
            20,
            0,
            PaceMode::TxTime,
        );
        assert_eq!(full40.max_spread_ns, 19_500_000);
        assert!(full40.interval_ns * (chunks - 1) as u64 <= 19_500_000);
    }

    #[test]
    fn clean_lan_skips_pacing_for_large_frames_and_both_slices() {
        for n in [4, 10, 26, 27, 64, 110, 224] {
            for prefix in [false, true] {
                let plan = compute_plan(
                    n * 1248, 1248, 52, 60_000, 16_666_667, prefix, 1200, 4, 0, PaceMode::Auto,
                );
                assert!(!plan.active);
                assert_eq!(plan.group, 52);
            }
        }
    }

    #[test]
    fn retry_reserves_only_accepted_slots_and_short_tail_stays_in_order() {
        let p = Pacer::new(PaceMode::Auto, true);
        let now = 1_000_000_000;
        let plan = p.schedule(now, 1_000_000);
        assert_eq!(plan.slot(0), now + 150_000);
        p.accepted(plan, 0);
        assert!(!p.pending(now));
        p.accepted(plan, 3);
        assert!(p.pending(now + 1_000_000));
        assert_eq!(p.schedule(now, 1_000_000).slot(0), plan.slot(3));
        let tail = p.schedule(now + 1_000_000, 0);
        assert!(tail.slot(0) > plan.slot(2));
        assert_eq!(tail.slot(1), tail.slot(0));
        p.accepted(tail, 2);
        assert!(!p.pending(tail.slot(0)));
        assert_eq!(p.clamps(), 0);
    }

    #[test]
    fn departure_times_are_monotonic_and_bounded() {
        let p = Pacer::new(PaceMode::TxTime, true);
        let now = 1_000_000_000;
        let window = p.schedule(now, 1_000_000);
        for i in 1..32 {
            assert!(window.slot(i) >= window.slot(i - 1));
            assert!(window.slot(i) <= now + 20_000_000);
        }
        p.accepted(window, 32);
        assert_eq!(p.clamps(), 1);
        assert_eq!(p.schedule(now, 0).slot(0), window.slot(31));
    }
}
