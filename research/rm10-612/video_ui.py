"""Add native video navigation to the pinned RC2.2 web UI without changing transports."""
from hashlib import sha256
from pathlib import Path

BASE = {
    "index.html": "49901a23581c4e4555a1c83818e5b47b258b053811b14777e39b9c3de34bae92",
    "kvm/index.html": "20ad3e8f5434569a4e429a6e6fe26b704e9fa10f4675939cb10b659f7250267f",
}
HERE = Path(__file__).resolve().parent


def replace(text, old, new):
    if text.count(old) != 1:
        raise ValueError("Unexpected Rackside markup near " + old[:45])
    return text.replace(old, new)


def render(path, blob):
    if sha256(blob).hexdigest() != BASE[path]:
        raise ValueError("Unrecognized Rackside web page " + path)
    text = blob.decode()
    session = path == "kvm/index.html"
    css = (HERE / "video-link.css").read_text()
    text = replace(text, "</head>", "<style>\n" + css + "</style>\n  </head>")
    link = (HERE / "video-link.html").read_text()
    link = link.replace("@ROOT@", "../" if session else "./")
    if not session:
        return replace(text, '<div id="apps-box">', link + '<div id="apps-box">').encode()
    # stream.js creates Hybrid only if it is absent. Supplying it at the same
    # position preserves its original radio value, fallback and saved selection.
    row = '<tr class="feature-disabled" id="stream-resolution">'
    text = replace(text, row, '<tr><td colspan="2">' + link + '</td></tr>\n            ' + row)
    radio = '<input type="radio" id="stream-mode-radio-mjpeg"'
    text = replace(text, radio, '''<input type="radio" id="stream-mode-radio-hybrid" name="stream-mode-radio" value="hybrid">
                          <label for="stream-mode-radio-hybrid" title="Direct Hybrid · NV12 and H.265">Hybrid<br>H.265</label>
                          ''' + radio)
    text = replace(text, '<summary>Video settings</summary>', '''<summary>Browser video settings</summary>''')
    text = replace(text, '<td><a target="_blank" href="https://docs.pikvm.org/webrtc">Video mode</a>:',
                   '<td>Browser video</td>')
    end = '<label for="stream-mode-radio-mjpeg">Legacy<br>MJPEG</label>\n                    </div>'
    return replace(text, end, end + '''
                    <div class="rm-hybrid-info">Direct Hybrid uses lossless NV12 for text and H.265 for motion.</div>''').encode()
