# SPDX-License-Identifier: GPL-3.0-or-later
"""Serve the reference chart alone on a chosen LAN interface for one hour."""

import argparse
import ipaddress
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
import signal

PAGE = """<!doctype html><html lang="ru"><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1">
<title>Prizma · Проверка 4:4:4</title>
<style>
*{box-sizing:border-box}body{margin:0;background:#0e1016;color:#fff;font:17px/1.4 system-ui,sans-serif}main{width:min(700px,92vw);margin:6vh auto}h1{font-size:30px}p{color:#c2c6cf}img{display:block;width:100%;height:auto;image-rendering:pixelated}button{font:inherit;font-weight:600;background:#b9f6d6;color:#172d23;border:none;border-radius:10px;padding:14px 21px;cursor:pointer}a{color:#b9f6d6;margin-left:18px}#msg{font-weight:600;color:#f9bf76}body.show{overflow:hidden;cursor:none;background:black}body.show main{display:none}body.show img{position:fixed;top:0;left:0;width:100vw;height:100vh;max-width:none}
</style>
<main><h1>Prizma · 1920 × 1080</h1><p>Откройте таблицу на весь экран. Когда она займёт экран целиком, без текста и полей, оставьте её открытой. Для выхода нажмите Esc.</p>
<p id="msg"></p><p><button id="start">На весь экран</button><a href="/1.png">Открыть PNG</a></p><div id="slot"></div><p>Если кнопка не сработала, нажмите F11. Для проверки нужен экран 1920 × 1080.</p></main>
<script>
const img=new Image(),slot=document.querySelector('#slot'),msg=document.querySelector('#msg');img.alt='Тестовая таблица RGB';img.src='/1.png';slot.appendChild(img);let active=false;
function fit(){let w=Math.round(innerWidth*devicePixelRatio),h=Math.round(innerHeight*devicePixelRatio);
let ready=w===1920&&h===1080&&img.naturalWidth===1920&&img.naturalHeight===1080;
if(ready&&active!==true){document.body.appendChild(img);active=true}
if(!ready&&active){slot.appendChild(img);active=false}
document.body.classList.toggle('show',ready);
msg.textContent=ready?'':('Область изображения сейчас '+w+' × '+h+' пикселей. Нужен полный экран 1920 × 1080.')}
img.onload=fit;addEventListener('resize',fit);document.addEventListener('fullscreenchange',fit);
document.getElementById('start').onclick=async()=>{try{await document.documentElement.requestFullscreen({navigationUI:'hide'})}catch(e){msg.textContent='Нажмите F11 для полноэкранного показа.'}setTimeout(fit,350)};fit();
</script></html>""".encode()

CHART = Path(__file__).resolve().parents[4] / "Prizma-OS-plan/sprint-18/Prizma-SDR-1920x1080.png"


class Chart(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def setup(self):
        super().setup()
        self.connection.settimeout(5)

    def do_HEAD(self):
        self.do_GET()

    def do_GET(self):
        peer = ipaddress.ip_address(self.client_address[0])
        if not peer.is_private or self.path not in ("/", "/1.png"):
            self.send_response(404)
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        data = self.server.page if self.path == "/" else self.server.chart
        self.send_response(200)
        self.send_header("Content-Type", "text/html; charset=utf-8" if self.path == "/" else "image/png")
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Cache-Control", "no-store")
        self.send_header("X-Content-Type-Options", "nosniff")
        self.send_header(
            "Content-Security-Policy",
            "default-src 'none'; img-src 'self'; style-src 'unsafe-inline'; "
            "script-src 'unsafe-inline'; frame-ancestors 'none'; base-uri 'none'",
        )
        self.end_headers()
        if self.command == "GET":
            self.wfile.write(data)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("address", type=ipaddress.IPv4Address)
    parser.add_argument("--motion", action="store_true", help="serve the scrolling test instead of the static page")
    parser.add_argument("--port", type=int, default=8188)
    args = parser.parse_args()
    if args.address.is_unspecified or not args.address.is_private or args.address.is_multicast:
        parser.error("bind to one private IPv4 address")
    data = CHART.read_bytes()
    if not data.startswith(bytes.fromhex("89504e470d0a1a0a")) or data[16:24] != bytes.fromhex("0000078000000438"):
        parser.error("expected the 1920x1080 PNG")
    with ThreadingHTTPServer((str(args.address), args.port), Chart) as server:
        server.chart = data
        server.page = Path(__file__).with_name("motion.html").read_bytes() if args.motion else PAGE
        print(f"http://{args.address}:{server.server_port}/", flush=True)
        signal.alarm(3600)
        server.serve_forever()


if __name__ == "__main__":
    main()
