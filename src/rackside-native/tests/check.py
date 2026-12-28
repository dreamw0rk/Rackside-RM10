"""Compile test-only input doubles and mTLS server on loopback. Never use a real profile."""
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import os
from pathlib import Path
import ssl
import subprocess as sp
import tempfile
import threading
import time
from urllib.parse import urlsplit, parse_qs

root = Path(__file__).resolve().parents[1]
ml = Path(os.environ["ML_CLIENT"])
out = Path(os.environ["OUT"])
sslroot = Path(os.environ.get("OPENSSL_ROOT_DIR", "/opt/homebrew/opt/openssl@3"))


class Server(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_GET(self):
        url = urlsplit(self.path)
        route = url.path
        paths.append(route)
        assert self.connection.getpeercert()
        # Stall only this connection. No late replies from a previous test.
        if (mode == "retry" and route == "/serverinfo" and paths.count(route) == 1
                or mode == "retry-apps" and route == "/applist" and paths.count(route) == 1
                or mode in ("timeout", "cancel-read") and route == "/serverinfo"):
            time.sleep(9)
            return
        if mode == "no-relaunch" and route == "/launch":
            self.send_response(200)
            self.send_header("Content-Length", "4096")
            self.end_headers()
            self.wfile.write(b"<root")
            self.wfile.flush()
            self.close_connection = True
            return
        busy = mode == "busy"
        bodies = {
            "/serverinfo": "<currentgame>0</currentgame><state>SERVER_" + ("BUSY" if busy else "FREE") + "</state>",
            "/applist": "<App><AppTitle>Other</AppTitle><ID>4</ID></App><App><AppTitle>RM10 HDMI</AppTitle><ID>73</ID></App>",
            "/launch": "<sessionUrl0>rtsp://127.0.0.1:48010</sessionUrl0>",
            "/cancel": "<cancel>1</cancel>",
        }
        if route == "/rm10/board/status":
            body = (
                '{"signal":"2304x1440","requested":"dvbm","ready":"dvbm",'
                '"running":true,"busy":false,"session":false,"videoFallback":false,'
                '"video":{"resolution":"2304x1440","adaptive":1,"cap":0,'
                '"boost":9,"aux":20,"idle":150,"repeat":5000,"wait":0}}'
            ).encode()
            self.send_response(200)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
            return
        if route == "/launch":
            query = parse_qs(url.query)
            assert query.get("prizmaaudio") == (["1"] if mode == "audio" else None)
            assert query.get("prizma422") == (["1"] if mode == "fhd120" else None)
            expected_mode = "1920x1080x120" if mode in ("fhd120", "auto120") else "2304x1440x60"
            assert query["appid"] == ["73"] and query["mode"] == [expected_mode]
        body = ('<root status_code="200">' + bodies[route] + '</root>').encode()
        self.send_response(200)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_POST(self):
        url = urlsplit(self.path)
        paths.append(url.path)
        assert self.connection.getpeercert()
        if url.path == "/rm10/rate":
            q = parse_qs(url.query)
            gen = q.get("gen", ["0"])[0]
            kbps = int(q.get("kbps", ["0"])[0])
            level = int(q.get("level", ["0"])[0])
            if gen == "0":
                gen, kbps, level = "18446744073709551615", 60000, 0
            body = (
                f'{{"v":2,"gen":"{gen}","current":{kbps},"ceiling":60000,'
                f'"level":{level},"pacing_kbps":{max(12000, kbps * 135 // 100)}}}'
            ).encode()
            self.send_response(200)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
            return
        self.send_response(404)
        self.send_header("Content-Length", "0")
        self.end_headers()


with tempfile.TemporaryDirectory() as td:
    tmp = Path(td)
    os.chdir(tmp)
    for key, cert in [("mac.key", "mac.crt"), ("test.key", "server.pem")]:
        sp.run([sslroot / "bin/openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes",
                "-days", "1", "-subj", "/CN=Test", "-keyout", key, "-out", cert],
               stderr=sp.DEVNULL, check=True)
    Path("uid").write_text("0011223344556677")
    server = ThreadingHTTPServer(("127.0.0.1", 0), Server)
    tls = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    tls.load_cert_chain("server.pem", "test.key")
    tls.load_verify_locations("mac.crt")
    tls.verify_mode = ssl.CERT_REQUIRED
    server.socket = tls.wrap_socket(server.socket, server_side=True)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    src = (root / "Control.m").read_text()
    src = src.replace("![Control valid:ip]", '![ip isEqual:@"127.0.0.1"]').replace("47984", str(server.server_port))
    Path("Local.m").write_text(src)
    sp.run(["clang", "-fobjc-arc", "-I", root, "-I", ml/"src", "-I", sslroot/"include",
            *["-DLiSend"+kind+"=stub"+kind for kind in
              ("KeyboardEvent", "MousePositionEvent", "MouseButtonEvent", "HighResHScrollEvent", "HighResScrollEvent")],
            root/"tests/Check.m", root/"Input.m", root/"KeyboardTools.m", "Local.m", out/"quiet/libmoonlight-common-c.a",
            out/"quiet/enet/libenet.a", sslroot/"lib/libcrypto.a", "-lexpat",
            "-framework", "Cocoa", "-framework", "QuartzCore", "-framework", "Security", "-o", "check"], check=True)
    sp.run(["clang", "-fobjc-arc", "-Wall", "-Wextra", "-Werror", root/"tests/settings.m",
            "-framework", "Foundation", "-framework", "CoreGraphics", "-o", "settings"], check=True)
    sp.run(["./settings"], check=True, timeout=12)
    sp.run(["clang", "-fobjc-arc", "-I", root, "-I", ml/"src", "-I", sslroot/"include",
            root/"tests/hdmi-legacy.m", root/"HDMI.m", root/"Control.m", out/"quiet/libmoonlight-common-c.a",
            out/"quiet/enet/libenet.a", sslroot/"lib/libcrypto.a", "-lexpat",
            "-framework", "Cocoa", "-framework", "QuartzCore", "-framework", "Security", "-o", "hdmi"], check=True)
    sp.run(["./hdmi"], check=True, timeout=12)
    for mode in ["free", "audio", "fhd120", "auto120", "wide120", "busy", "inband",
                 "retry", "retry-apps", "timeout", "cancel-read", "cancel-launch", "no-relaunch", "badpin"]:
        paths = []
        if mode == "badpin":
            Path("server.pem").write_bytes(Path("mac.crt").read_bytes())
        sp.run(["./check", td, mode], check=True, timeout=20)
        expected = {
            "free": ["/serverinfo", "/applist", "/launch", "/cancel"],
            "busy": ["/serverinfo"],
            "retry": ["/serverinfo", "/serverinfo", "/applist", "/launch", "/cancel"],
            "retry-apps": ["/serverinfo", "/applist", "/applist", "/launch", "/cancel"],
            "timeout": ["/serverinfo", "/serverinfo"],
            "cancel-read": ["/serverinfo"],
            "cancel-launch": ["/serverinfo", "/applist"],
            "no-relaunch": ["/serverinfo", "/applist", "/launch"],
            "badpin": [],
            "inband": ["/rm10/rate", "/rm10/rate", "/rm10/board/status"],
        }
        assert paths == expected.get(mode, expected["free"]), (mode, paths)
        print(mode, "OK")
    server.shutdown()
