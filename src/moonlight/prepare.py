"""Prepare a private copy of the pinned upstream transport with an opt-in private LAN allowlist."""

import hashlib
import re
import sys
import tarfile
from pathlib import Path

src = Path(sys.argv[1])
if (
    hashlib.sha256(src.read_bytes()).hexdigest()
    != "a0dbd4e50ae3ef6121c91234b298bae81d60746772d0a7a144b3fa38844e1043"
):
    raise RuntimeError("Unexpected Mooncrater package checksum")
with tarfile.open(src) as f:
    f.extractall("build", filter="data")
root = Path("build/mooncrater-0.1.0/src/transport/moonlight")


def patch(name, before, after, n=1):
    path = root / name
    text = path.read_text()
    if text.count(before) != n:
        raise RuntimeError(name + " changed")
    path.write_text(text.replace(before, after))


for path, count in [("webserver/mod.rs", 2), ("rtsp.rs", 1)]:
    text = (root / path).read_text()
    # Only the TLS/HTTP control plane admits new clients.
    admission = "lan::admit" if path.startswith("webserver/") else "rm10_allowed"

    changed, n = re.subn(
        r"(let \(connection, address\) = listener\s+\.accept\(\)\s+\.await\s+\.map_err\([^;]+;)",
        r"\1\n                                if !super::" + admission + "(address) { continue; }",
        text,
    )
    if n != count:
        raise RuntimeError("Unexpected listener implementation")
    (root / path).write_text(changed)
for kind in ["audio", "video"]:
    patch(
        "session/stream/" + kind + "/mod.rs",
        'if &buf[..len] == b"PING" {',
        'if !crate::transport::moonlight::rm10_allowed(address) { continue; }\n                    if &buf[..len] == b"PING" {',
    )
# A URL must never be able to approve its own pairing. Only the local PIN file can.
patch("webserver/mod.rs", "self.pin(params)", "not_found()")
patch("webserver/mod.rs", "self.submit_pin(request).await", "not_found()")
patch(
    "server.rs",
    "let mdns = MdnsDiscovery::spawn(&config.address, config.webserver.port, &config.name);",
    "",
)
patch("server.rs", "mdns: Some(mdns),", "mdns: None,")
(root / "lan.rs").write_bytes(Path("transport/lan.rs").read_bytes())
(root / "inband.rs").write_bytes(Path("transport/inband.rs").read_bytes())
with (root / "mod.rs").open("a") as f:
    f.write("\nmod inband;\nmod lan;\nuse lan::owns as rm10_allowed;\n")

web = "webserver/mod.rs"
patch(web, "let address = connection.local_addr()", "let remote = address; let address = connection.local_addr()", 2)
patch(web, "server.serve(", "server.serve(remote,", 2)
patch(web, "async fn serve(\n\t\t&self,", "async fn serve(\n\t\t&self, remote: SocketAddr,")
# PairingRequest.client_ip must identify the connecting peer on the panel.
# Keep the local address for server info and the upstream (disabled) PIN URL.
patch(web, "local_address,\n\t\t\t\t\t\t&self.server_certs,",
      "local_address, remote,\n\t\t\t\t\t\t&self.server_certs,", 2)
pairing = "webserver/pairing.rs"
patch(pairing, "local_address: Option<SocketAddr>,",
      "local_address: Option<SocketAddr>, remote: SocketAddr,", 2)
patch(pairing, "local_address,\n\t\t\t\t\tserver_certs,",
      "local_address, remote,\n\t\t\t\t\tserver_certs,")
patch(pairing, "client_ip: local_address.map(|addr| addr.ip()),", "client_ip: Some(remote.ip()),")
patch(pairing, "_ = pin_notifier.notified() => {},",
      """_ = pin_notifier.notified() => {},
        _ = tokio::time::sleep(std::time::Duration::from_secs(45)) => {
            return bad_request("Pairing request expired.".to_string());
        },""")
patch(web, "self.launch(params, local_address).await", "self.launch(remote, params, local_address).await")
patch(web, "async fn launch(\n\t\t&self,", "async fn launch(\n\t\t&self, remote: SocketAddr,")
patch(web, ".initialize_session(SessionContext {", ".initialize_session(SessionContext { rm10_peer: remote,")
patch("session/mod.rs", "pub struct SessionContext {", "pub struct SessionContext {\n    pub rm10_peer: std::net::SocketAddr,")
patch("session/manager.rs", "self.session = None;", "crate::transport::moonlight::lan::set_owner(None); self.session = None;")
patch("session/manager.rs", "let session = InitializedSession::new(", "let owner = context.rm10_peer; let session = InitializedSession::new(")
patch("session/manager.rs", "guard.keys_tx = Some(tx);",
      "crate::transport::moonlight::lan::set_owner(Some(owner)); guard.keys_tx = Some(tx);")
for action in ("self.resume(params, local_address).await", "self.cancel().await"):
    patch(web, action, 'if !super::rm10_allowed(remote) { return Ok(unauthorized("Not the active viewer.")); } ' + action)
patch(web, "=> self.unpair(params).await,", "=> { if let Some(err) = self.verify_paired_client(&peer_cert_fingerprint) { return Ok(err); } self.unpair(params).await },", 2)
patch(
    web,
    """\t\t\t\t(&Method::GET, "/cancel") => {""",
    """\t\t\t\t(&Method::GET, "/rm10/rate") | (&Method::POST, "/rm10/rate") => {
\t\t\t\t\tif let Some(resp) = self.verify_paired_client(&peer_cert_fingerprint) {
\t\t\t\t\t\treturn Ok(resp);
\t\t\t\t\t}
\t\t\t\t\tsuper::inband::handle_rate(remote, params).await
\t\t\t\t},
\t\t\t\t(&Method::GET, "/rm10/board/status")
\t\t\t\t| (&Method::POST, "/rm10/board/video")
\t\t\t\t| (&Method::POST, "/rm10/board/rgb") => {
\t\t\t\t\tif let Some(resp) = self.verify_paired_client(&peer_cert_fingerprint) {
\t\t\t\t\t\treturn Ok(resp);
\t\t\t\t\t}
\t\t\t\t\tsuper::inband::handle_board(request.uri().path(), params).await
\t\t\t\t},
\t\t\t\t(&Method::GET, "/cancel") => {""",
)
control = "session/stream/control/mod.rs"
patch(
    control,
    "connected_peer = Some(peer_id);",
    "if host.peer(peer_id).is_some_and(|p| crate::transport::moonlight::rm10_allowed(p.address())) { connected_peer = Some(peer_id); }",
)
patch(
    control,
    "Ok(Some(Event::Receive { ref packet, .. })) => {",
    "Ok(Some(Event::Receive { peer_id, ref packet, .. })) => { if connected_peer != Some(peer_id) { continue; }",
)
# Also request video encryption from clients that normally disable it for LAN.
patch(
    "rtsp.rs",
    "// Codec advertisement must match",
    r"""result.push_str("a=x-ss-general.encryptionRequested:2\n");
        // Codec advertisement must match""",
)

# The GameStream peer must authenticate the input payload with its negotiated
# session key. Reject plaintext input even from the configured network peer.
patch(
    control,
    "let decrypted;\n\t\t\t\tif let ControlMessage::Encrypted(message) = control_message {",
    """let authenticated_input = matches!(&control_message, ControlMessage::Encrypted(_));
                let decrypted;
                if let ControlMessage::Encrypted(message) = control_message {""",
)
patch(
    control,
    "let _ = input_handler.handle_raw_input(event, feedback_tx.clone()).await;",
    "if authenticated_input { let _ = input_handler.handle_raw_input(event, feedback_tx.clone()).await; }",
)

# Moonlight Qt reads a DisplayMode child for each available resolution.
patch(
    "webserver/mod.rs",
    "<SupportedDisplayMode></SupportedDisplayMode>",
    "<SupportedDisplayMode>"
    + "".join(
        f"<DisplayMode><Width>{w}</Width><Height>{h}</Height>"
        "<RefreshRate>60</RefreshRate></DisplayMode>"
        for w, h in ((1920, 1080), (2560, 1440), (2304, 1440), (1920, 1200), (3440, 1440))
    )
    + "</SupportedDisplayMode>",
)
# Drop unsupported keys without printing any keyboard data.
inputs = "session/stream/control/input/"
patch(
    inputs + "keyboard.rs",
    'ok_or_else(|| tracing::warn!("Unknown keycode: {}", buffer[5]))',
    "ok_or(())",
)
for action in ("Pressing", "Releasing"):
    patch(
        inputs + "mod.rs",
        'tracing::trace!("' + action + ' key: {key:?} (keycode: {keycode})");',
        "",
    )
patch(
    inputs + "keyboard.rs",
    "Key::NonUsBackslash => Some(86),",
    "Key::NonUsBackslash => Some(86),\nKey::SysRq | Key::Print => Some(99),\n"
    + "".join(f"Key::F{i} => Some({i + 170}),\n" for i in range(13, 25)),
)

# On /resume upstream only swaps keys and ignores subsequent ANNOUNCE settings.
# HDMI is independent of the GameStream session. Reopen the transport so the
# encoder and input bridge receive the new client's actual stream parameters.
patch(
    "session/manager.rs",
    "\tfeedback_rx: crossbeam_channel::Receiver<FeedbackCommand>,\n\tactive_video_context: Arc<std::sync::Mutex<Option<VideoStreamContext>>>,\n}",
    "\tfeedback_rx: crossbeam_channel::Receiver<FeedbackCommand>,\n\tactive_video_context: Arc<std::sync::Mutex<Option<VideoStreamContext>>>,\n\tresume_lock: Arc<Mutex<()>>,\n}",
)
patch(
    "session/manager.rs",
    "\t\t\tfeedback_rx,\n\t\t\tactive_video_context,\n\t\t})",
    "\t\t\tfeedback_rx,\n\t\t\tactive_video_context,\n\t\t\tresume_lock: Arc::new(Mutex::new(())),\n\t\t})",
)
patch(
    "session/manager.rs",
    """\t\tlet guard = self.inner.lock().await;

\t\tif guard.session.is_none() {
\t\t\ttracing::warn!("No active session to update keys for.");
\t\t\treturn Err(());
\t\t}

\t\tif let Some(keys_tx) = &guard.keys_tx {
\t\t\tkeys_tx.send_replace(keys);
\t\t} else {
\t\t\ttracing::warn!("No active session to update keys for.");
\t\t}

\t\tOk(())""",
    """        let _resume_guard = self.resume_lock.lock().await;
        let mut context = self.get_session_context().await?.ok_or(())?;
        context.keys = SessionKeys::Keys(keys);
        self.stop_session().await?;
        self.initialize_session(context).await?;
        self.launch_session().await""",
)

# The checksum above also pins the transport functions patched for split HEVC.
from slices import prepare_slices  # noqa: E402

prepare_slices(root, patch)

from transport import prepare_transport  # noqa: E402

prepare_transport(root, patch)

# Audio is requested per authenticated launch. A later resume with new
# session keys must opt in again. All ordinary Moonlight clients get silence.
patch("session/mod.rs","pub audio_channels: AudioChannels,", "pub audio_channels: AudioChannels,\n    pub rm10_audio: bool,")
patch("webserver/mod.rs","keys: SessionKeys::new(remote_input_key, remote_input_key_id),",
      """keys: SessionKeys::new(remote_input_key, remote_input_key_id),
                rm10_audio: params.get("prizmaaudio").map(String::as_str) == Some("1"),""")
patch("session/manager.rs", "context.keys = SessionKeys::Keys(keys);",
      "context.keys = SessionKeys::Keys(keys);\n        context.rm10_audio = false;")
patch("../../seam/stream.rs","pub encrypt_audio: bool,", "pub encrypt_audio: bool,\n    pub rm10_audio: bool,")
patch("../web/server.rs","encrypt_audio: false,", "encrypt_audio: false,\n            rm10_audio: false,")
patch("rtsp.rs","let audio_stream_context = AudioStreamContext {",
      """let rm10_audio = self.session_manager.get_session_context().await.ok().flatten()
            .is_some_and(|session| session.rm10_audio);
        let audio_stream_context = AudioStreamContext {
            rm10_audio,""")
