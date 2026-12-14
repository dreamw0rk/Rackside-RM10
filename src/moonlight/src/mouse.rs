// One local connection per authenticated HDMI session. A broken connection
// releases all buttons in the helper. No keyboard or raw KVMD messages.
use mooncrater::InputEvent;
use std::{
    io::Write,
    os::unix::net::UnixStream,
    time::{Duration, Instant},
};

const PATH: &str = "/run/rm10-moonlight/mouse/bridge.sock";
fn packet(ev: InputEvent) -> Option<[u8; 9]> {
    use InputEvent::*;
    let (kind, fields) = match ev {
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

pub struct Mouse {
    stream: Option<UnixStream>,
    retry: Instant,
    next_ping: Instant,
}
impl Mouse {
    pub fn new() -> Self {
        let now = Instant::now();
        Self {
            stream: None,
            retry: now,
            next_ping: now,
        }
    }
    pub fn event(&mut self, ev: InputEvent) {
        if let Some(data) = packet(ev) {
            self.send(&data)
        }
    }
    pub fn poll(&mut self) {
        if Instant::now() >= self.next_ping {
            self.send(&[0; 9])
        }
    }
    fn send(&mut self, data: &[u8]) {
        let now = Instant::now();
        if self.stream.is_none() && now >= self.retry {
            self.retry = now + Duration::from_millis(150);
            if let Ok(sock) = UnixStream::connect(PATH) {
                if sock.set_nonblocking(true).is_ok() {
                    self.stream = Some(sock)
                }
            }
        }
        if let Some(s) = self.stream.as_mut() {
            // A short write cannot become the prefix of a later event.
            if s.write_all(data).is_err() {
                self.stream = None;
            }
        }
        self.next_ping = now + Duration::from_millis(250);
    }
}
#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn restrict_forwarding() {
        use InputEvent::*;
        assert!(packet(KeyDown { keycode: 16 }).is_none());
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
