// One local connection per authenticated HDMI session. A broken connection
// releases held keys and buttons in the helper. No raw KVMD messages.
use mooncrater::InputEvent;
use std::{
    io::{self, Write},
    os::{fd::AsRawFd, unix::net::UnixStream},
    time::{Duration, Instant},
};

fn wait_writable(sock: &UnixStream, timeout_ms: i32) -> bool {
    let mut p = libc::pollfd {
        fd: sock.as_raw_fd(),
        events: libc::POLLOUT,
        revents: 0,
    };
    // SAFETY: p points to a valid pollfd entry with length 1.
    let rc = unsafe { libc::poll(&mut p, 1, timeout_ms) };
    rc > 0 && (p.revents & libc::POLLOUT) != 0 && (p.revents & (libc::POLLERR | libc::POLLHUP)) == 0
}

const PATH: &str = "/run/rm10-moonlight/mouse/bridge.sock";
// Standard PC keyboard evdev codes supported by KVMD, excluding power.
fn keyboard(k: u32) -> bool {
    matches!(k, 1..=83 | 86..=88 | 96..=100 | 102..=111 | 119 | 125..=126 | 183..=194)
}
fn packet(ev: InputEvent) -> Option<[u8; 9]> {
    use InputEvent::*;
    let (kind, fields) = match ev {
        KeyDown { keycode: k } if keyboard(k) => (5, [k as i16, 1, 0, 0]),
        KeyUp { keycode: k } if keyboard(k) => (5, [k as i16, 0, 0, 0]),
        MouseMoveAbsolute {
            x,
            y,
            screen_width: w,
            screen_height: h,
        } if w > 0 && h > 0 => (1, [x, y, w, h]),
        MouseMoveRelative { dx, dy } => (2, [dx, dy, 0, 0]),
        MouseButtonDown {
            button: b @ 0x110..=0x114,
        } => (3, [b as i16, 1, 0, 0]),
        MouseButtonUp {
            button: b @ 0x110..=0x114,
        } => (3, [b as i16, 0, 0, 0]),
        ScrollVertical { amount } => (4, [0, amount, 0, 0]),
        ScrollHorizontal { amount } => (4, [amount, 0, 0, 0]),
        _ => return None,
    };
    let mut out = [0u8; 9];
    out[0] = kind;
    for (dst, v) in out[1..].chunks_exact_mut(2).zip(fields) {
        dst.copy_from_slice(&v.to_be_bytes());
    }
    Some(out)
}

pub struct Bridge {
    ping: [u8; 9],
    stream: Option<UnixStream>,
    retry: Instant,
    next_ping: Instant,
}
impl Bridge {
    pub fn new(size: (u32, u32)) -> Self {
        let now = Instant::now();
        let mut s = Self {
            ping: [0; 9],
            stream: None,
            retry: now,
            next_ping: now,
        };
        s.poll(size);
        s
    }
    pub fn event(&mut self, ev: InputEvent) {
        if let Some(data) = packet(ev) {
            self.send(&data)
        }
    }
    pub fn poll(&mut self, size: (u32, u32)) {
        let (w, h) = (size.0 as i16, size.1 as i16);
        if self.ping[1..3] != w.to_be_bytes()
            || self.ping[3..5] != h.to_be_bytes()
            || Instant::now() >= self.next_ping
        {
            self.ping[1..3].copy_from_slice(&w.to_be_bytes());
            self.ping[3..5].copy_from_slice(&h.to_be_bytes());
            let ping = self.ping;
            self.send(&ping)
        }
    }
    fn send(&mut self, data: &[u8]) {
        let now = Instant::now();
        if self.stream.is_none() && now >= self.retry {
            self.retry = now + Duration::from_millis(150);
            if let Ok(mut sock) = UnixStream::connect(PATH) {
                if sock.set_nonblocking(true).is_ok()
                    && (data[0] == 0 || sock.write_all(&self.ping).is_ok())
                {
                    self.stream = Some(sock)
                }
            }
        }
        let mut sent_ok = false;
        if let Some(s) = self.stream.as_mut() {
            // Drop only whole unsent packets on transient backpressure; close
            // on a partial write or real error so held keys survive brief stalls.
            let mut written = 0usize;
            let mut failed = false;
            let mut dropped = false;
            while written < data.len() {
                match s.write(&data[written..]) {
                    Ok(0) => {
                        failed = true;
                        break;
                    }
                    Ok(n) => written += n,
                    Err(e) if e.kind() == io::ErrorKind::Interrupted => continue,
                    Err(e) if e.kind() == io::ErrorKind::WouldBlock => {
                        if !wait_writable(s, 2) {
                            if written == 0 {
                                dropped = true;
                            } else {
                                failed = true;
                            }
                            break;
                        }
                    }
                    Err(_) => {
                        failed = true;
                        break;
                    }
                }
            }
            if failed {
                self.stream = None;
            } else if !dropped {
                sent_ok = true;
            }
        }
        if sent_ok {
            self.next_ping = now + Duration::from_millis(250);
        }
    }
}
#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn restrict_forwarding() {
        use InputEvent::*;
        for keycode in [0, 84, 116, 142, 272, 65552, u32::MAX] {
            assert!(packet(KeyDown { keycode }).is_none());
            assert!(packet(KeyUp { keycode }).is_none());
        }
        assert_eq!(
            packet(KeyDown { keycode: 16 }),
            Some([5, 0, 16, 0, 1, 0, 0, 0, 0])
        );
        assert_eq!(
            packet(KeyUp { keycode: 97 }),
            Some([5, 0, 97, 0, 0, 0, 0, 0, 0])
        );
        assert!(packet(MouseButtonUp { button: 5 }).is_none());
        assert!(
            packet(MouseMoveAbsolute {
                x: 1,
                y: 0,
                screen_width: 0,
                screen_height: 10
            })
            .is_none()
        );
        assert_eq!(
            packet(MouseButtonDown { button: 0x110 }),
            Some([3, 1, 16, 0, 1, 0, 0, 0, 0])
        );
        assert_eq!(
            packet(MouseMoveRelative { dx: -2, dy: 3 }),
            Some([2, 255, 254, 0, 3, 0, 0, 0, 0])
        );
        assert_eq!(
            packet(ScrollVertical { amount: -120 }),
            Some([4, 0, 0, 255, 136, 0, 0, 0, 0])
        );
    }
}
