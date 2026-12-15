"""Adapt the pinned Mooncrater transport for a pair of encrypted HEVC blocks."""


def prepare_slices(root, patch):
    video = "session/stream/video/"
    pkt = video + "packetizer.rs"
    ing = video + "ingress.rs"
    mod = video + "mod.rs"
    buf = video + "shard_batch.rs"
    patch(
        "../../seam/mod.rs",
        "pub struct EncodedFrame {",
        """pub struct EncodedFrame {
    /// Only the RM10 HEVC bridge can supply a second part.
    pub rm10_tail: Option<crossbeam_channel::Receiver<Vec<u8>>>,
    /// Original uStreamer CLOCK_MONOTONIC marker, not wall clock.
    pub rm10_capture_us: u64,""",
    )
    # Preserve the public packetize API and whole-frame callers. Each
    # partial call uses a separate FEC group but retains a single frame
    # number, timestamp, continuous RTP sequence and GCM nonce stream.
    signature = "\tpub fn packetize(\n"
    patch(
        pkt,
        signature,
        """    pub fn packetize(
        &mut self, data: &[u8], key: bool, size: usize, minimum: u32, fec: u8,
        number: u32, seq: &mut u32, pts: u32, latency: u16,
    ) -> Result<ShardBatch, ()> {
        self.rm10_part(None,data,key,size,minimum,fec,number,seq,pts,latency)
    }

    #[allow(clippy::too_many_arguments)]
    pub(super) fn rm10_part(
""",
    )
    patch(
        pkt,
        "\t\tencoded_data: &[u8],",
        "\t\tpart: Option<u8>,\n\t\tencoded_data: &[u8],",
    )
    patch(
        pkt,
        "let packet_data_len = VIDEO_FRAME_HEADER_SIZE + encoded_data.len();",
        """let second = part == Some(1);
        let packet_data_len = encoded_data.len() + if second {0} else {VIDEO_FRAME_HEADER_SIZE};
        if part.is_some() && (is_key_frame || !self.encrypt || self.cipher.is_none()
            || part.unwrap() > 1 || packet_data_len == 0
            || (!second && packet_data_len % requested_shard_payload_size != 0)) {
            return Err(());
        }""",
    )
    patch(
        pkt,
        "let last_block_index = (nr_blocks.min(4) as u8 - 1) << 6;",
        """if part.is_some() && nr_blocks != 1 { return Err(()); }
        let last_block_index = if part.is_some() { 1 << 6 } else { (nr_blocks.min(4) as u8 - 1) << 6 };""",
    )
    patch(
        pkt, "((block_index as u8) << 4)", "(part.unwrap_or(block_index as u8) << 4)", 2
    )
    patch(
        pkt,
        "\t\t\t\tcopy_header_and_data(\n",
        """                if second {
                    shard[PAYLOAD_OFFSET..PAYLOAD_OFFSET+payload_len]
                        .copy_from_slice(&encoded_data[payload_start..payload_start+payload_len]);
                    *sequence_number += 1;
                    continue;
                }
                copy_header_and_data(
""",
    )
    patch(
        mod,
        "pub encoded_bytes: usize,",
        """pub encoded_bytes: usize,
    /// First block handed to the socket worker, relative to capture.
    pub rm10_first: std::time::Duration,
    pub rm10_prefix: usize,""",
    )
    patch(
        buf,
        "pub struct ShardBatch {",
        """pub struct ShardBatch {
    pub(super) rm10_trace: Option<(u32, std::time::Instant, u64, u8)>,""",
    )
    patch(
        buf,
        "pub fn empty() -> Self {\n\t\tSelf {",
        """pub fn empty() -> Self {
        Self { rm10_trace: None,""",
    )
    patch(
        buf,
        "ShardBatch {\n\t\t\tdata: self.data,",
        """ShardBatch {
            rm10_trace: None,
            data: self.data,""",
    )
    patch(
        mod,
        "let mut sent_batches = 0u64;",
        """let mut sent_batches = 0u64;
        let fixture = std::env::var("RM10_SOURCE").as_deref() == Ok("pattern");
        // Private, one-session timing probe. No payloads, hashes, or sizes.
        // Never overwrite an existing live trace, including a symlink.
        let mut rm10_log = if fixture {
            std::fs::File::create("ml.socket").ok()
        } else if std::path::Path::new("live-timing").is_file()
            && std::fs::read_to_string("/proc/sys/kernel/osrelease")
                .is_ok_and(|s| matches!(s.trim(), "6.12.69-rm10-slice1" | "6.1.172")) {
            std::fs::File::create_new("live.socket").ok()
        } else { None };
        let mut rm10_tail_log=None;""",
    )
    patch(
        mod,
        "Ok(failed_chunks) => {",
        """Ok(failed_chunks) => {
                                    if let (Some(log), Some((number, start, stamp, split))) = (&mut rm10_log, batch.rm10_trace) {
                                        use std::io::Write;
                                        let elapsed = start.elapsed().as_micros();
                                        if split == 2 {
                                            if !fixture && number<=75000 {
                                                if let Some(f)=rm10_tail_log.get_or_insert_with(||std::fs::File::create_new("live.tail").ok()){
                                                    let _=writeln!(f,"{number} {stamp} {elapsed} 2 {failed_chunks}");
                                                }
                                            }
                                        } else if fixture {
                                            let _ = writeln!(log, "{number} {elapsed} {failed_chunks}");
                                        } else if number <= 75000 {
                                            let _ = writeln!(log, "{number} {stamp} {elapsed} {} {failed_chunks}", split);
                                        }
                                    }""",
    )
    # Only complete shards go in the first block. Carry the remainder to
    # block 2 so no padding is inserted between HEVC NALs. Annex B clients
    # ignore the last-payload length (used for AV1) and strip end padding.
    text = (root / ing).read_text()
    start = text.index("let encoded_bytes = frame.data.len();")
    end = text.index("// Forward HDR mode state", start)
    patch(
        ing,
        text[start:end],
        r"""let is_key_frame = frame.is_key_frame;
        let mut data = frame.data;
        let mut encoded_bytes = data.len();
        let mut rm10_prefix = 0;
        let mut rm10_first = Duration::ZERO;
        let mut packetize_dur = Duration::ZERO;
        let mut send_dur = Duration::ZERO;
        let mut emit = |part, bytes: &[u8]| -> Result<_, ()> {
            let start = Instant::now();
            let mut batch = packetizer.rm10_part(
                part, bytes, is_key_frame, ctx.packet_size, ctx.minimum_fec_packets,
                config.fec_percentage, frame_number, &mut sequence_number,
                rtp_timestamp, latency_100us,
            )?;
            let done = Instant::now();
            packetize_dur += done - start;
            batch.rm10_trace = Some((frame_number, frame.capture_ts, frame.rm10_capture_us,
                part.map_or(0, |v| v+1)));
            packet_tx.blocking_send(batch).map_err(|_| ())?;
            let sent = Instant::now();
            send_dur += sent - done;
            if part != Some(1) {
                rm10_first = sent.saturating_duration_since(frame.capture_ts);
            }
            Ok(sent)
        };
        if let Some(tail) = frame.rm10_tail {
            let shard = ctx.packet_size.saturating_sub(16);
            let count = (data.len()+8).checked_div(shard).unwrap_or(0);
            if !is_key_frame && shard > 8 && (3..=220).contains(&count) {
                rm10_prefix = count * shard - 8;
                if emit(Some(0), &data[..rm10_prefix]).is_err() {
                    send_control(EncoderControl::RequestIdr);
                    continue;
                }
            }
            let Ok(rest) = tail.recv_timeout(Duration::from_millis(150)) else {
                send_control(EncoderControl::RequestIdr);
                continue;
            };
            encoded_bytes += rest.len();
            data.drain(..rm10_prefix);
            data.extend_from_slice(&rest);
        }
        let Ok(t_sent) = emit((rm10_prefix > 0).then_some(1), &data) else {
            send_control(EncoderControl::RequestIdr);
            continue;
        };

        """,
    )
    patch(ing, "let packetize_dur = t_packetized - t_start;", "")
    patch(ing, "let send_dur = t_sent - t_packetized;", "")
    patch(
        ing,
        "stats_tx.send(FrameStats {",
        "stats_tx.send(FrameStats { rm10_first, rm10_prefix,",
    )
