//! One private stream per authenticated HDMI session. No video child process.
//! The lease is published only after bind. An inode-specific path prevents
//! stale producers from appending data to the next session.
use super::*;
use std::fs::{File, OpenOptions};
#[cfg(target_os = "linux")]
use std::os::fd::AsRawFd;
use std::os::unix::{
    fs::{FileExt, MetadataExt, OpenOptionsExt, PermissionsExt},
    net::{UnixListener, UnixStream},
};
use std::path::{Path, PathBuf};

const LEASE_MAGIC: u32 = 0x524d3130;

fn now_ns() -> u64 {
    let mut ts = libc::timespec {
        tv_sec: 0,
        tv_nsec: 0,
    };
    // SAFETY: ts is a valid writable timespec.
    let rc = unsafe { libc::clock_gettime(libc::CLOCK_MONOTONIC, &mut ts) };
    assert_eq!(rc, 0, "clock_gettime(CLOCK_MONOTONIC) failed");
    (ts.tv_sec as u64) * 1_000_000_000 + (ts.tv_nsec as u64)
}

struct Lease {
    file: File,
    inode: u64,
    lease: PathBuf,
    path: PathBuf,
    socket: UnixListener,
    next: Instant,
}
impl Lease {
    fn acquire(root: &Path, kbps: usize) -> io::Result<Self> {
        if !(1000..=60000).contains(&kbps) {
            return Err(io::Error::other("invalid target"));
        }
        let lease = root.join("hdmi.lease");
        let temp = root.join(format!(".au-{}-{}", std::process::id(), now_us()));
        let mut file = OpenOptions::new()
            .write(true)
            .create_new(true)
            .mode(0o600)
            .open(&temp)?;
        let result = (|| {
            let mut buf = [0u8; 16];
            buf[0..4].copy_from_slice(&(kbps as u32).to_le_bytes());
            buf[4..8].copy_from_slice(&LEASE_MAGIC.to_le_bytes());
            buf[8..16].copy_from_slice(&now_ns().to_le_bytes());
            file.write_all(&buf)?;
            let inode = file.metadata()?.ino();
            let path = root.join(format!("au-{inode}.sock"));
            let socket = UnixListener::bind(&path)?;
            let result = (|| {
                fs::set_permissions(&path, fs::Permissions::from_mode(0o600))?;
                socket.set_nonblocking(true)?;
                fs::rename(&temp, &lease)?;
                mooncrater::rm10::LEASE_INO.store(inode, Ordering::Release);
                Ok(())
            })();
            if let Err(e) = result {
                let _ = fs::remove_file(&path);
                return Err(e);
            }
            Ok(Self {
                file,
                inode,
                lease,
                path,
                socket,
                next: Instant::now(),
            })
        })();
        if result.is_err() {
            let _ = fs::remove_file(temp);
        }
        result
    }
    fn refresh(&mut self) -> io::Result<()> {
        if Instant::now() >= self.next {
            self.file.write_all_at(&now_ns().to_le_bytes(), 8)?;
            self.next = Instant::now() + Duration::from_millis(100);
        }
        Ok(())
    }
    fn accept(&mut self, stop: &AtomicBool) -> io::Result<UnixStream> {
        let start = Instant::now();
        while !stop.load(Ordering::Acquire) && start.elapsed() < Duration::from_secs(6) {
            self.refresh()?;
            match self.socket.accept() {
                Ok((stream, _)) => {
                    check_peer(&stream)?;
                    stream.set_read_timeout(Some(Duration::from_millis(100)))?;
                    stream.set_write_timeout(Some(Duration::from_millis(50)))?;
                    return Ok(stream);
                }
                Err(e) if e.kind() == io::ErrorKind::WouldBlock => {
                    thread::sleep(Duration::from_millis(2))
                }
                Err(e) => return Err(e),
            }
        }
        Err(io::Error::new(io::ErrorKind::TimedOut, "no capture worker"))
    }
}
impl Drop for Lease {
    fn drop(&mut self) {
        let _ = mooncrater::rm10::LEASE_INO.compare_exchange(
            self.inode,
            0,
            Ordering::AcqRel,
            Ordering::Acquire,
        );
        if fs::symlink_metadata(&self.lease).is_ok_and(|m| m.ino() == self.inode) {
            let _ = fs::remove_file(&self.lease);
        }
        let _ = fs::remove_file(&self.path);
    }
}

#[cfg(target_os = "linux")]
fn check_peer(stream: &UnixStream) -> io::Result<()> {
    let mut p = libc::ucred {
        pid: 0,
        uid: 0,
        gid: 0,
    };
    let mut len = std::mem::size_of_val(&p) as libc::socklen_t;
    // SAFETY: p and len designate valid writable objects for this getsockopt.
    let rc = unsafe {
        libc::getsockopt(
            stream.as_raw_fd(),
            libc::SOL_SOCKET,
            libc::SO_PEERCRED,
            std::ptr::addr_of_mut!(p).cast(),
            &mut len,
        )
    };
    if rc != 0 || len as usize != std::mem::size_of_val(&p) || p.uid != unsafe { libc::geteuid() } {
        return Err(io::Error::new(
            io::ErrorKind::PermissionDenied,
            "wrong capture uid",
        ));
    }
    Ok(())
}
#[cfg(not(target_os = "linux"))]
fn check_peer(_stream: &UnixStream) -> io::Result<()> {
    Err(io::Error::other("direct capture requires Linux"))
}

struct Reader<'a> {
    stream: UnixStream,
    lease: &'a mut Lease,
    stop: &'a AtomicBool,
}
impl Read for Reader<'_> {
    fn read(&mut self, buf: &mut [u8]) -> io::Result<usize> {
        let start = Instant::now();
        while !self.stop.load(Ordering::Acquire) && start.elapsed() < Duration::from_secs(2) {
            self.lease.refresh()?;
            match self.stream.read(buf) {
                Err(e)
                    if matches!(
                        e.kind(),
                        io::ErrorKind::WouldBlock | io::ErrorKind::TimedOut
                    ) =>
                {
                    continue;
                }
                result => return result,
            }
        }
        Err(io::Error::new(io::ErrorKind::TimedOut, "capture stopped"))
    }
}

pub(super) fn run(
    kbps: usize,
    tx: Sender<EncodedFrame>,
    cmd: Receiver<EncoderControl>,
    stop: Arc<AtomicBool>,
    mode: Arc<AtomicU8>,
) -> io::Result<()> {
    let mut lease = Lease::acquire(Path::new("."), kbps)?;
    watch_capture(&stop, || {
        let stream = lease.accept(&stop)?;
        let control = stream.try_clone()?;
        let reader = Reader {
            stream,
            lease: &mut lease,
            stop: &stop,
        };
        forward(
            reader,
            control,
            tx.clone(),
            cmd.clone(),
            stop.clone(),
            mode.clone(),
        )
    })
}

// A timing change can stall the ISP before it closes the AU socket. Retain
// the authenticated session's lease so the replacement full-frame worker
// can attach. A fresh forward() discards partial data and requires an IDR.
// accept and read both check stop while waiting and use bounded timeouts.
fn watch_capture(stop: &AtomicBool, mut attach: impl FnMut() -> io::Result<()>) -> io::Result<()> {
    while !stop.load(Ordering::Acquire) {
        match attach() {
            Err(e)
                if matches!(
                    e.kind(),
                    io::ErrorKind::UnexpectedEof
                        | io::ErrorKind::TimedOut
                        | io::ErrorKind::ConnectionReset
                        | io::ErrorKind::BrokenPipe
                ) =>
            {
                continue;
            }
            result => return result,
        }
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn stalled_capture_can_rejoin_but_never_after_session_stop() {
        let stop = AtomicBool::new(false);
        let mut attempts = 0;
        watch_capture(&stop, || {
            attempts += 1;
            match attempts {
                1 => Err(io::ErrorKind::TimedOut.into()), // stalled ISP
                2 => Err(io::ErrorKind::TimedOut.into()), // waiting for signal
                3 => Err(io::ErrorKind::UnexpectedEof.into()),
                4 => {
                    stop.store(true, Ordering::Release);
                    Err(io::ErrorKind::TimedOut.into())
                }
                _ => panic!("session already closed"),
            }
        })
        .unwrap();
        assert_eq!(attempts, 4);
    }

    #[test]
    fn capture_protocol_and_peer_errors_still_end_the_worker() {
        for kind in [io::ErrorKind::PermissionDenied, io::ErrorKind::Other] {
            let mut called = false;
            let result = watch_capture(&AtomicBool::new(false), || {
                assert!(!called);
                called = true;
                Err(kind.into())
            });
            assert_eq!(result.unwrap_err().kind(), kind);
        }
    }

    #[test]
    fn lease_publishes_bound_socket_and_only_removes_own_files() {
        let dir = PathBuf::from(format!("/tmp/au-{}-{}", std::process::id(), now_us()));
        fs::create_dir(&dir).unwrap();
        assert!(Lease::acquire(&dir, 60001).is_err());
        let mut a = Lease::acquire(&dir, 20000).unwrap();
        let original = a.path.clone();
        assert_eq!(fs::metadata(&original).unwrap().mode() & 0o777, 0o600);
        let raw = fs::read(&a.lease).unwrap();
        assert_eq!(raw.len(), 16);
        assert_eq!(&raw[0..4], &20000u32.to_le_bytes());
        assert_eq!(&raw[4..8], &LEASE_MAGIC.to_le_bytes());
        let first_ts = u64::from_le_bytes(raw[8..16].try_into().unwrap());
        let _stream = UnixStream::connect(&original).unwrap();
        #[cfg(target_os = "linux")]
        a.accept(&AtomicBool::new(false)).unwrap();
        thread::sleep(Duration::from_millis(110));
        a.refresh().unwrap();
        let refreshed = fs::read(&a.lease).unwrap();
        let next_ts = u64::from_le_bytes(refreshed[8..16].try_into().unwrap());
        assert!(next_ts >= first_ts);
        let b = Lease::acquire(&dir, 60000).unwrap();
        assert_ne!(a.inode, b.inode);
        drop(a);
        assert!(!original.exists());
        let b_raw = fs::read(&b.lease).unwrap();
        assert_eq!(b_raw.len(), 16);
        assert_eq!(&b_raw[0..4], &60000u32.to_le_bytes());
        assert_eq!(&b_raw[4..8], &LEASE_MAGIC.to_le_bytes());
        assert!(b.path.exists());
        drop(b);
        fs::remove_dir(dir).unwrap();
    }
}
