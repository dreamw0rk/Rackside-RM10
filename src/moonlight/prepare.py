"""Prepare a private copy of the pinned upstream transport with a one-Mac allowlist."""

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
    # Require a single configured peer before handling TCP, including pairing.

    changed, n = re.subn(
        r"(let \(connection, address\) = listener\s+\.accept\(\)\s+\.await\s+\.map_err\([^;]+;)",
        r"\1\n                                if !super::rm10_allowed(address) { continue; }",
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
with (root / "mod.rs").open("a") as f:
    f.write("""
fn rm10_allowed(addr: std::net::SocketAddr) -> bool {
    std::env::var("RM10_PEER").ok().and_then(|s|s.parse().ok()) == Some(addr.ip())
}
""")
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
        for w, h in ((1920, 1080), (2560, 1440), (2304, 1440), (1920, 1200))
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
    """        let mut context = self.get_session_context().await?.ok_or(())?;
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
