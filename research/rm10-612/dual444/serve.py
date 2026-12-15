"""Serve only the self-contained line marker on the local interface."""

import base64
import hashlib
import ipaddress
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
import sys
import time

data = Path(__file__).with_name("chart-sync.html").read_bytes()
script = data.split(b"<script>")[1].split(b"</script>")[0]
digest = base64.b64encode(hashlib.sha256(script).digest()).decode()
host = str(ipaddress.IPv4Address(sys.argv[1]))
lan = ipaddress.ip_network(host + "/24", strict=False)
assert lan.is_private


class Chart(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_GET(self):
        if self.path != "/" or ipaddress.ip_address(self.client_address[0]) not in lan:
            self.send_error(404)
            return
        self.send_response(200)
        self.send_header("Content-Type", "text/html; charset=utf-8")
        self.send_header(
            "Content-Security-Policy",
            f"default-src 'none'; style-src 'unsafe-inline'; script-src 'sha256-{digest}'; frame-ancestors 'none'; base-uri 'none'",
        )
        self.send_header("Cache-Control", "no-store")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)
        print("chart sent", flush=True)


with ThreadingHTTPServer((host, 8845), Chart) as server:
    server.timeout = 2
    end = time.monotonic() + 1800
    while time.monotonic() < end:
        server.handle_request()
