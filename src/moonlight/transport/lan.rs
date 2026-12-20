// RM10 has a single video encoder and one live session. The management
// listener can admit a LAN, but the media path belongs to the TLS launcher.
use std::net::{IpAddr, Ipv4Addr, SocketAddr};
use std::sync::atomic::{AtomicU32, Ordering};

static ACTIVE: AtomicU32 = AtomicU32::new(0);

fn parse_private_cidr(cidr: &str) -> Option<(u32, u32)> {
    let (ip_str, prefix_str) = cidr.split_once('/')?;
    let base: Ipv4Addr = ip_str.parse().ok()?;
    let prefix: u32 = prefix_str.parse().ok()?;
    if !(16..=30).contains(&prefix) {
        return None;
    }
    let mask = u32::MAX << (32 - prefix);
    let net = u32::from(base);
    if net & !mask != 0 {
        return None;
    }
    let bcast = net | !mask;
    if !Ipv4Addr::from(net).is_private() || !Ipv4Addr::from(bcast).is_private() {
        return None;
    }
    Some((net, mask))
}

fn permits(peer: &str, lan: Option<&str>, bind: Ipv4Addr, incoming: IpAddr) -> bool {
    let IpAddr::V4(ip) = incoming else {
        return false;
    };
    if ip == bind || !bind.is_private() || !ip.is_private() {
        return false;
    }
    match lan {
        None => peer.parse::<Ipv4Addr>() == Ok(ip),
        Some(cidr) => {
            let Some((net, mask)) = parse_private_cidr(cidr) else {
                return false;
            };
            let bcast = net | !mask;
            let b = u32::from(bind);
            let i = u32::from(ip);
            (b & mask) == net && (i & mask) == net && b != net && b != bcast && i != net && i != bcast
        }
    }
}

pub(super) fn admit(addr: SocketAddr) -> bool {
    let Ok(peer) = std::env::var("RM10_PEER") else {
        return false;
    };
    let Some(bind) = std::env::var("RM10_BIND").ok().and_then(|s| s.parse().ok()) else {
        return false;
    };
    let lan = std::env::var_os("RM10_LAN");
    permits(
        &peer,
        lan.as_ref().map(|s| s.to_str().unwrap_or("")),
        bind,
        addr.ip(),
    )
}

// Called under the session manager lock on successful initialization/reset.
pub(super) fn set_owner(addr: Option<SocketAddr>) {
    let value = match addr {
        Some(SocketAddr::V4(v4)) => u32::from(*v4.ip()),
        _ => 0,
    };
    ACTIVE.store(value, Ordering::Release);
}

pub(super) fn owns(addr: SocketAddr) -> bool {
    let owner = ACTIVE.load(Ordering::Acquire);
    owner != 0 && addr.ip() == IpAddr::V4(Ipv4Addr::from(owner))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn every_host_except_self_network_and_broadcast() {
        let local = Ipv4Addr::new(192, 168, 88, 10);
        let lan = Some("192.168.88.0/24");
        for n in 0..=255 {
            let ip = IpAddr::V4(Ipv4Addr::new(192, 168, 88, n));
            assert_eq!(
                permits("192.168.88.20", lan, local, ip),
                !matches!(n, 0 | 10 | 255)
            );
            assert_eq!(permits("192.168.88.20", None, local, ip), n == 20);
        }
        for other in [
            "192.168.87.254",
            "192.168.89.1",
            "10.1.2.3",
            "::1",
            "127.0.0.1",
            "8.8.8.8",
        ] {
            assert!(!permits(other, lan, local, other.parse().unwrap()));
        }
        assert!(!permits(
            "192.168.88.20",
            Some("0.0.0.0/0"),
            local,
            "192.168.88.20".parse().unwrap()
        ));
    }

    #[test]
    fn stream_owner_follows_session_and_ignores_source_port() {
        let a = "192.168.88.30:1111".parse().unwrap();
        let b = "192.168.88.40:1111".parse().unwrap();
        assert!(!owns(a));
        set_owner(Some(a));
        assert!(owns("192.168.88.30:2222".parse().unwrap()) && !owns(b));
        set_owner(None);
        assert!(!owns(a) && !owns(b));
        set_owner(Some(b));
        assert!(owns(b) && !owns(a));
        set_owner(None);
    }

    #[test]
    fn arbitrary_private_cidr_and_rejected_ranges() {
        assert!(permits(
            "10.10.2.5",
            Some("10.10.0.0/16"),
            Ipv4Addr::new(10, 10, 1, 1),
            IpAddr::V4(Ipv4Addr::new(10, 10, 2, 5))
        ));
        assert!(!permits(
            "10.10.0.0",
            Some("10.10.0.0/16"),
            Ipv4Addr::new(10, 10, 1, 1),
            IpAddr::V4(Ipv4Addr::new(10, 10, 0, 0))
        ));
        assert!(!permits(
            "10.10.255.255",
            Some("10.10.0.0/16"),
            Ipv4Addr::new(10, 10, 1, 1),
            IpAddr::V4(Ipv4Addr::new(10, 10, 255, 255))
        ));
        assert!(!permits(
            "10.11.0.1",
            Some("10.10.0.0/16"),
            Ipv4Addr::new(10, 10, 1, 1),
            IpAddr::V4(Ipv4Addr::new(10, 11, 0, 1))
        ));
        assert!(permits(
            "172.16.4.2",
            Some("172.16.4.0/30"),
            Ipv4Addr::new(172, 16, 4, 1),
            IpAddr::V4(Ipv4Addr::new(172, 16, 4, 2))
        ));
        assert!(!permits(
            "172.16.4.3",
            Some("172.16.4.0/30"),
            Ipv4Addr::new(172, 16, 4, 1),
            IpAddr::V4(Ipv4Addr::new(172, 16, 4, 3))
        ));
        for bad in [
            "192.168.0.0/15",
            "192.168.88.1/24",
            "192.168.88.0/31",
            "127.0.0.0/24",
            "100.64.0.0/16",
            "8.8.8.0/24",
            "not-a-cidr",
        ] {
            assert!(parse_private_cidr(bad).is_none(), "should reject {bad}");
        }
    }
}
