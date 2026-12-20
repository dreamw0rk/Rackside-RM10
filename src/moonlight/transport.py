"""Apply checked patches to the private, checksum-pinned Mooncrater source."""

import shutil


def prepare_transport(root, patch):
    video = "session/stream/video/"
    buf, pkt, ing, udp = (
        video + stem + ".rs"
        for stem in ("shard_batch", "packetizer", "ingress", "gso_socket")
    )
    shutil.copyfile("transport/rm10.rs", root / "../../rm10.rs")
    with (root / "../../lib.rs").open("a") as f:
        f.write("\npub mod rm10;\n")
    shutil.copyfile("transport/mmsg.rs", root / video / "mmsg.rs")
    patch(
        video + "mod.rs",
        "pub mod gso_socket;",
        '#[cfg(target_os="linux")]\nmod mmsg;\npub mod gso_socket;',
    )
    patch(
        udp,
        "udp_state: UdpSocketState,",
        """udp_state: UdpSocketState,
    #[cfg(target_os="linux")]
    mode: super::mmsg::Mode,
    #[cfg(target_os="linux")]
    pacer: super::mmsg::Pacer,""",
    )
    patch(
        udp,
        "Ok(Self { socket, udp_state })",
        """#[cfg(target_os="linux")]
        let mode=super::mmsg::Mode::selected();
        #[cfg(target_os="linux")]
        let pacer=super::mmsg::Pacer::new_for_socket(std::os::fd::AsRawFd::as_raw_fd(&socket));
        #[cfg(target_os="linux")]
        eprintln!("RM10 UDP {:?} segments={} pace={:?} txtime={}",mode,udp_state.max_gso_segments(),pacer.mode,pacer.use_txtime());
        Ok(Self { socket, udp_state, #[cfg(target_os="linux")] mode, #[cfg(target_os="linux")] pacer })""",
    )
    patch(
        udp,
        "if self.udp_state.max_gso_segments() > 1 {",
        """#[cfg(target_os="linux")]
        if let std::net::SocketAddr::V4(peer)=addr {
            use super::mmsg::{self,Mode};
            let size=batch.shard_size();
            if size==0 || batch.as_bytes().is_empty(){return 0;}
            if size<=MAX_UDP_PAYLOAD && !matches!(self.mode,Mode::Gso) {
                let group=if matches!(self.mode,Mode::Segments){
                    gso_segments_per_send(self.udp_state.max_gso_segments(), size)
                } else {1};
                let is_prefix=batch.rm10_trace.is_some_and(|t| t.3 == 1);
                return mmsg::send(&self.socket,peer,batch.as_bytes(),size,group,is_prefix,&self.pacer).await;
            }
        }
        if self.udp_state.max_gso_segments() > 1 {""",
    )
    patch(
        video + "mod.rs",
        "GSO send failed for {failed_chunks} chunk(s), sent per-shard instead",
        "UDP fallback for {failed_chunks} chunk(s)",
    )

    # Recycle only after the asynchronous UDP worker drops the owned batch.
    patch(
        buf,
        "impl ShardBatch {",
        """impl Drop for ShardBatch {
        fn drop(&mut self) { crate::rm10::RTP.put(std::mem::take(&mut self.data)); }
    }
    impl ShardBatch {""",
    )
    patch(buf, "data: Vec::new(),", "data: crate::rm10::RTP.get(0),")
    patch(buf, "pub struct ShardBuf {", "pub struct ShardBuf {\n    offset: usize,")
    patch(
        buf,
        "pub fn new(shard_count: usize, data_size: usize, prefix_size: usize) -> Self {",
        """pub fn new(shard_count: usize, data_size: usize, prefix_size: usize) -> Self {
        Self::append(&mut ShardBatch::empty(),shard_count,data_size,prefix_size)
    }
    pub(super) fn append(batch:&mut ShardBatch,shard_count: usize, data_size: usize, prefix_size: usize) -> Self {
        let mut data=std::mem::take(&mut batch.data);
        let offset=data.len();
        assert!(offset==0 || batch.shard_size==prefix_size+data_size);
        data.resize(offset+shard_count*(prefix_size+data_size),0);""",
    )
    patch(buf, "data: vec![0u8; shard_count * stride],", "data, offset,")
    patch(
        buf,
        "let start = index * self.stride",
        "let start = self.offset + index * self.stride",
        2,
    )
    patch(
        buf,
        "let ptr = self.data.as_mut_ptr();",
        "let ptr = self.data[self.offset..].as_mut_ptr();",
    )
    patch(
        buf,
        "impl ShardBuf {",
        """impl ShardBuf {
        #[cfg(target_arch="aarch64")]
        pub(super) fn parity(&mut self,matrix:&crate::rm10::parity::Matrix) {
            matrix.encode(&mut self.data[self.offset..],self.stride,self.prefix_size);
        }""",
    )
    patch(
        pkt,
        "ShardBuf::new(total_shards, requested_shard_size, prefix_size)",
        "ShardBuf::append(&mut all_shards,total_shards,requested_shard_size,prefix_size)",
    )
    patch(
        pkt,
        "all_shards.extend_from(&shard_buf.into_batch());",
        "all_shards=shard_buf.into_batch();",
    )
    patch(
        pkt,
        "fec_encoders: HashMap<(usize, usize), ReedSolomon>,",
        """fec_encoders: HashMap<(usize, usize), ReedSolomon>,
        #[cfg(target_arch="aarch64")]
        matrices:HashMap<(usize,usize),crate::rm10::parity::Matrix>,""",
    )
    patch(
        pkt,
        "fec_encoders: HashMap::new(),",
        """fec_encoders: HashMap::new(),
        #[cfg(target_arch="aarch64")]
        matrices:HashMap::new(),""",
    )
    patch(
        pkt,
        "Some(self.get_fec_encoder(nr_data_shards, nr_parity_shards)?)",
        """#[cfg(target_arch="aarch64")]
                let codec=self.matrices.entry((nr_data_shards,nr_parity_shards))
                    .or_insert_with(||crate::rm10::parity::Matrix::new(nr_data_shards,nr_parity_shards));
                #[cfg(not(target_arch="aarch64"))]
                let codec=self.get_fec_encoder(nr_data_shards,nr_parity_shards)?;
                Some(codec)""",
    )
    patch(
        pkt,
        "let mut fec_slices = shard_buf.as_fec_slices();",
        """#[cfg(not(target_arch="aarch64"))]
                let mut fec_slices = shard_buf.as_fec_slices();""",
    )
    patch(
        pkt,
        "encoder\n\t\t\t\t\t.encode(&mut fec_slices)",
        """#[cfg(target_arch="aarch64")]
                shard_buf.parity(encoder);
                #[cfg(not(target_arch="aarch64"))]
                encoder.encode(&mut fec_slices)""",
    )
    patch(
        ing,
        "data.extend_from_slice(&rest);",
        "data.extend_from_slice(&rest); crate::rm10::AU.put(rest);",
    )
    patch(
        ing,
        "// Forward HDR mode state changes",
        "crate::rm10::AU.put(data);\n        // Forward HDR mode state changes",
    )
