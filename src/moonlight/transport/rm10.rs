//! Bounded recycling between the capture, RTP and UDP workers. Buffers move
//! by ownership. Never reuse a buffer while a packet or send is outstanding.
use crossbeam_channel::{Receiver, Sender, bounded};
use std::sync::{
    LazyLock,
    atomic::{AtomicU32, AtomicU64},
};

pub static TARGET_KBPS: AtomicU32 = AtomicU32::new(0);
pub static FRAME_NS: AtomicU64 = AtomicU64::new(16_666_667);
pub static PACKET_SIZE: AtomicU32 = AtomicU32::new(1200);
pub static LEASE_INO: AtomicU64 = AtomicU64::new(0);
pub static LINK_RTT_MS: AtomicU32 = AtomicU32::new(0);
pub static LINK_GAPS: AtomicU32 = AtomicU32::new(0);

pub struct Pool(Sender<Vec<u8>>, Receiver<Vec<u8>>);
impl Pool {
    fn new() -> Self {
        let (tx, rx) = bounded(4);
        Self(tx, rx)
    }
    pub fn get(&self, len: usize) -> Vec<u8> {
        let mut v = self.1.try_recv().unwrap_or_default();
        v.resize(len, 0);
        v
    }
    pub fn take(&self, cap: usize) -> Vec<u8> {
        let mut v = self.1.try_recv().unwrap_or_default();
        v.clear();
        v.reserve(cap);
        v
    }
    pub fn put(&self, mut data: Vec<u8>) {
        if (1..=2 * 1024 * 1024).contains(&data.capacity()) {
            // Clear the logical length. Resize zeroes padding before reuse.
            data.clear();
            let _ = self.0.try_send(data);
        }
    }
}
pub static AU: LazyLock<Pool> = LazyLock::new(Pool::new);
pub(crate) static RTP: LazyLock<Pool> = LazyLock::new(Pool::new);

#[cfg(target_arch = "aarch64")]
pub(crate) mod parity {
    use crate::transport::moonlight::fec_matrix::nanors_parity_matrix;
    use std::arch::aarch64::*;
    use std::sync::LazyLock;
    // Each coefficient has two nibble tables. GF multiplication distributes
    // over XOR. The coefficients use exactly the client's Cauchy matrix.
    static TABLE: LazyLock<[[u8; 32]; 256]> = LazyLock::new(|| {
        std::array::from_fn(|c| {
            std::array::from_fn(|i| {
                fec_rs::galois::mul(
                    c as u8,
                    if i < 16 {
                        i as u8
                    } else {
                        ((i - 16) << 4) as u8
                    },
                )
            })
        })
    });
    pub(crate) struct Matrix {
        data: usize,
        coefficients: Vec<u8>,
    }
    impl Matrix {
        pub(crate) fn new(data: usize, parity: usize) -> Self {
            Self {
                data,
                coefficients: nanors_parity_matrix(data, parity),
            }
        }
        pub(crate) fn encode(&self, block: &mut [u8], stride: usize, prefix: usize) {
            assert!(stride > prefix && self.data > 0);
            let (input, output) = block.split_at_mut(self.data * stride);
            assert_eq!(output.len(), self.coefficients.len() / self.data * stride);
            let tables = &*TABLE;
            for (row, shard) in self
                .coefficients
                .chunks_exact(self.data)
                .zip(output.chunks_exact_mut(stride))
            {
                let dst = &mut shard[prefix..];
                // ShardBuf appends zero-filled parity slots, excluding the IV/tag.
                for (&coefficient, src) in row.iter().zip(input.chunks_exact(stride)) {
                    let src = &src[prefix..];
                    let table = &tables[coefficient as usize];
                    let mut i = 0;
                    // SAFETY: AArch64 RM10 and Apple Silicon targets provide NEON.
                    // Loads and stores stay within disjoint equal-length slices.
                    unsafe {
                        let low = vld1q_u8(table.as_ptr());
                        let high = vld1q_u8(table.as_ptr().add(16));
                        let mask = vdupq_n_u8(15);
                        while i + 16 <= src.len() {
                            let x = vld1q_u8(src.as_ptr().add(i));
                            let prior = vld1q_u8(dst.as_ptr().add(i));
                            let a = vqtbl1q_u8(low, vandq_u8(x, mask));
                            let b = vqtbl1q_u8(high, vshrq_n_u8::<4>(x));
                            vst1q_u8(dst.as_mut_ptr().add(i), veorq_u8(prior, veorq_u8(a, b)));
                            i += 16;
                        }
                    }
                    for j in i..src.len() {
                        let x = src[j] as usize;
                        dst[j] ^= table[x & 15] ^ table[16 + (x >> 4)];
                    }
                }
            }
        }
    }
}
