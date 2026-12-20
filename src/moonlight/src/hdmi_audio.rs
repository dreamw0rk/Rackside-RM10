// SPDX-License-Identifier: GPL-3.0-or-later
//! Optional, nonblocking 48 kHz stereo input. No recording, no default
//! microphone, no access to ALSA until this session has requested audio.
use std::time::{Duration, Instant};

pub fn permitted(source: bool, requested: bool, encrypted: bool, channels: usize) -> bool {
    source && requested && encrypted && channels == 2
}

pub struct Capture {
    live: Option<backend::Pcm>,
    retry: Instant,
    enabled: bool,
}

impl Capture {
    pub fn new(enabled: bool) -> Self {
        Self {
            live: None,
            retry: Instant::now(),
            enabled,
        }
    }
    pub fn is_live(&self) -> bool {
        self.live.is_some()
    }
    pub fn frame(&mut self, channels: usize) -> Vec<f32> {
        let mut samples = vec![0.; channels * 480];
        if !self.enabled || channels != 2 {
            return samples;
        }
        if self.live.is_none() && Instant::now() >= self.retry {
            self.live = backend::Pcm::open();
            self.retry = Instant::now() + Duration::from_secs(3);
        }
        if let Some(pcm) = &mut self.live {
            if !pcm.read(&mut samples) {
                self.live = None;
                self.retry = Instant::now() + Duration::from_secs(3);
                samples.fill(0.);
            }
        }
        samples
    }
}

#[cfg(target_os = "linux")]
mod backend {
    use std::ffi::{c_char, c_int, c_long, c_uint, c_ulong, c_void};
    type Handle = *mut c_void;
    type Open = unsafe extern "C" fn(*mut Handle, *const c_char, c_int, c_int) -> c_int;
    type Setup = unsafe extern "C" fn(Handle, c_int, c_int, c_uint, c_uint, c_int, c_uint) -> c_int;
    type Single = unsafe extern "C" fn(Handle) -> c_int;
    type Read = unsafe extern "C" fn(Handle, *mut c_void, c_ulong) -> c_long;
    type Recover = unsafe extern "C" fn(Handle, c_int, c_int) -> c_int;
    type Wait = unsafe extern "C" fn(Handle, c_int) -> c_int;
    pub(super) struct Pcm {
        lib: Handle,
        device: Handle,
        close: Single,
        readi: Read,
        recover: Recover,
        wait: Wait,
        wide: bool,
    }
    impl Drop for Pcm {
        fn drop(&mut self) {
            unsafe {
                (self.close)(self.device);
                libc::dlclose(self.lib);
            }
        }
    }
    impl Pcm {
        pub(super) fn open() -> Option<Self> {
            // All operations run on the audio thread. Close the handle
            // on each failure path, including incomplete ALSA installations.
            unsafe {
                let lib = libc::dlopen(
                    c"libasound.so.2".as_ptr(),
                    libc::RTLD_NOW | libc::RTLD_LOCAL,
                );
                if lib.is_null() {
                    return None;
                }
                macro_rules! symbol {
                    ($key:literal,$ty:ty) => {{
                        let p = libc::dlsym(lib, concat!($key, "\0").as_ptr().cast());
                        if p.is_null() {
                            libc::dlclose(lib);
                            return None;
                        }
                        std::mem::transmute::<Handle, $ty>(p)
                    }};
                }
                let open = symbol!("snd_pcm_open", Open);
                let setup = symbol!("snd_pcm_set_params", Setup);
                let readi = symbol!("snd_pcm_readi", Read);
                let close = symbol!("snd_pcm_close", Single);
                let recover = symbol!("snd_pcm_recover", Recover);
                let wait = symbol!("snd_pcm_wait", Wait);
                for wide in [false, true] {
                    let mut device = std::ptr::null_mut();
                    // SND_PCM_STREAM_CAPTURE, blocking mode (0). Never select "default".
                    if open(&mut device, c"hw:CARD=rockchiphdmiins,DEV=0".as_ptr(), 1, 0) < 0 {
                        break;
                    }
                    // S16_LE or S32_LE, RW_INTERLEAVED. No resampling.
                    if setup(device, if wide { 10 } else { 2 }, 3, 2, 48000, 0, 40000) == 0 {
                        return Some(Self {
                            lib,
                            device,
                            close,
                            readi,
                            recover,
                            wait,
                            wide,
                        });
                    }
                    close(device);
                }
                libc::dlclose(lib);
            }
            None
        }
        pub(super) fn read(&mut self, out: &mut [f32]) -> bool {
            let mut raw = [0i32; 960];
            let stride = if self.wide { 2 } else { 1 };
            let deadline = std::time::Instant::now() + std::time::Duration::from_millis(25);
            let mut got = 0usize;
            while got < 480 {
                let now = std::time::Instant::now();
                if now >= deadline {
                    break;
                }
                let left_ms = deadline.duration_since(now).as_millis().clamp(1, 25) as c_int;
                let ready = unsafe { (self.wait)(self.device, left_ms) };
                if ready == 0 {
                    break;
                }
                if ready < 0 {
                    if ready == -libc::EAGAIN || ready == -libc::EINTR {
                        continue;
                    }
                    if unsafe { (self.recover)(self.device, ready, 1) } < 0 {
                        return false;
                    }
                    continue;
                }
                let need = (480 - got) as c_ulong;
                let n = unsafe { (self.readi)(self.device, raw[got * stride..].as_mut_ptr().cast(), need) };
                if n == -(libc::EAGAIN as c_long) || n == -(libc::EINTR as c_long) || n == 0 {
                    continue;
                }
                if n < 0 {
                    if unsafe { (self.recover)(self.device, n as c_int, 1) } < 0 {
                        return false;
                    }
                    continue;
                }
                if n > need as c_long {
                    return false;
                }
                got += n as usize;
            }
            super::convert(out, &raw, got, self.wide);
            true
        }
    }
}
#[cfg(not(target_os = "linux"))]
mod backend {
    pub struct Pcm;
    impl Pcm {
        pub fn open() -> Option<Self> {
            None
        }
        pub fn read(&mut self, _: &mut [f32]) -> bool {
            false
        }
    }
}
#[cfg(any(target_os = "linux", test))]
fn convert(out: &mut [f32], raw: &[i32], frames: usize, wide: bool) {
    for (i, s) in out.iter_mut().take(frames * 2).enumerate() {
        *s = if wide {
            raw[i] as f32 / 2147483648.
        } else {
            ((raw[i / 2] >> (16 * (i % 2))) as i16) as f32 / 32768.
        };
    }
}
#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn opt_in() {
        for mask in 0..16 {
            assert_eq!(
                permitted(
                    mask & 1 != 0,
                    mask & 2 != 0,
                    mask & 4 != 0,
                    if mask & 8 != 0 { 2 } else { 6 }
                ),
                mask == 15
            );
        }
        assert_eq!(Capture::new(false).frame(2), vec![0.; 960]);
    }
    #[test]
    fn samples() {
        let mut y = [0.; 4];
        convert(&mut y, &[0x40008000], 1, false);
        assert_eq!(y, [-1., 0.5, 0., 0.]);
        convert(&mut y, &[i32::MIN, 1 << 29], 1, true);
        assert_eq!(y, [-1., 0.25, 0., 0.]);
    }
}
