#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Prizma Admin. Run locally on the owner computer. No device HTTP listener."""
import argparse
import http.server
import json
import os
from pathlib import Path
import secrets
import subprocess
import sys
import threading
import time
from device import Device, DeviceError, require

BASE=Path(__file__).resolve().parent
ASSETS={'/':('index.html','text/html; charset=utf-8'),'/app.js':('app.js','text/javascript; charset=utf-8'),
        '/style.css':('style.css','text/css; charset=utf-8'),'/mark.svg':('mark.svg','image/svg+xml'),
        '/front.png':('front.png','image/png')}

class Panel(http.server.ThreadingHTTPServer):
    allow_reuse_address=False
    daemon_threads=True
    def __init__(self,device):
        super().__init__(('127.0.0.1',0), Handler)
        self.origin=f'http://127.0.0.1:{self.server_port}'
        self.device=device
        self.keys=threading.Lock()
        self.tickets={}
        self.tokens={}
        self.actions=threading.Lock()
    def enter(self):
        with self.keys:
            token=secrets.token_urlsafe(32)
            self.tickets={k:t for k,t in self.tickets.items() if t>time.monotonic()}
            self.tickets[token]=time.monotonic()+60
            return self.origin+'/#'+token
    def exchange(self,value):
        with self.keys:
            now=time.monotonic()
            require(isinstance(value,str) and self.tickets.pop(value,0)>now,'Откройте панель из Prizma Admin.',401)
            self.tokens={k:t for k,t in self.tokens.items() if t>now}
            if len(self.tokens)>=10:self.tokens.pop(next(iter(self.tokens)))
            token=secrets.token_urlsafe(32)
            self.tokens[token]=now+43200
            return dict(token=token)
    def authenticate(self,token,logout=False):
        with self.keys:
            require(self.tokens.get(token,0)>time.monotonic(),'Сеанс истёк. Откройте Prizma Admin заново.',401)
            if logout:self.tokens.pop(token,None)

class Handler(http.server.BaseHTTPRequestHandler):
    server_version='Prizma'
    sys_version=''
    def setup(self):
        super().setup()
        self.connection.settimeout(20)
    def log_message(self,*args):
        pass
    def send_body(self,status,content,mime='application/json; charset=utf-8'):
        if isinstance(content,dict):
            content=json.dumps(content,ensure_ascii=False,separators=(',',':')).encode()
        self.send_response(status)
        self.send_header('Content-Type',mime)
        self.send_header('Content-Length',str(len(content)))
        self.send_header('Cache-Control','no-store')
        self.send_header('X-Frame-Options','DENY')
        self.send_header('X-Content-Type-Options','nosniff')
        self.send_header('Referrer-Policy','no-referrer')
        self.send_header('Permissions-Policy','camera=(), microphone=(), geolocation=()')
        self.send_header('Content-Security-Policy',"default-src 'none'; script-src 'self'; style-src 'self'; img-src 'self' data:; connect-src 'self'; base-uri 'none'; frame-ancestors 'none'; form-action 'none'; object-src 'none'")
        self.end_headers()
        self.wfile.write(content)
    def body(self):
        require(not self.headers.get('Transfer-Encoding') and len(self.headers.get_all('Content-Length',[]))==1)
        require(self.headers.get_content_type()=='application/json','Ожидается JSON.',415)
        length=self.headers.get('Content-Length','')
        require(length.isdecimal() and len(length)<=4 and 0<int(length)<=2048,'Недопустимый размер запроса.',413)
        raw=self.rfile.read(int(length))
        try:
            value=json.loads(raw)
        except (ValueError,RecursionError,UnicodeError):
            raise DeviceError('Повреждённый запрос.',400) from None
        require(isinstance(value,dict))
        return value
    def route(self):
        server=self.server
        require(self.client_address[0]=='127.0.0.1' and self.headers.get_all('Host')==[server.origin[7:]],
                'Требуется локальный адрес.',403)
        require(self.headers.get('Sec-Fetch-Site') in (None,'same-origin','none') and
                self.headers.get_all('Origin',[]) in ([],[server.origin]),'Неизвестный источник запроса.',403)
        post=self.command=='POST'
        if post:
            require(self.headers.get('Origin')==server.origin,'Требуется запрос из панели.',403)
        elif self.path in ASSETS:
            name,mime=ASSETS[self.path]
            return self.send_body(200,(BASE/'public'/name).read_bytes(),mime)
        if post and self.path=='/api/session':
            data=self.body()
            require(set(data)=={'ticket'})
            return self.send_body(200,server.exchange(data['ticket']))
        token=self.headers.get('X-Prizma-Session')
        server.authenticate(token,post and self.path=='/api/logout')
        if post and self.path=='/api/logout':
            return self.send_body(200,dict(ok=True))
        if not post and self.path in ('/api/state','/api/state?refresh=1'):
            return self.send_body(200,server.device.read('?' in self.path))
        if post and self.path=='/api/diagnostics':
            return self.send_body(200,server.device.diagnostics(self.body()))
        if post and self.path=='/api/change':
            data=self.body()
            require(server.actions.acquire(blocking=False),'Дождитесь завершения текущей команды.',409)
            try:
                state=server.device.change(data)
            finally:server.actions.release()
            return self.send_body(200,state)
        raise DeviceError('Запрос не поддерживается.',404)
    def handle_api(self):
        try:
            self.route()
        except DeviceError as e:self.send_body(e.status,dict(error=str(e)))
        except (BrokenPipeError,TimeoutError,ConnectionResetError):pass
        except Exception:self.send_body(500,dict(error='Не удалось выполнить операцию. Обновите состояние.'))
    do_GET=handle_api
    do_POST=handle_api

def serve(panel,bridge=False):
    if bridge:
        print(panel.enter(),flush=True)
        def listen():
            try:
                for line in sys.stdin:
                    if line.strip()=='open':
                        print(panel.enter(),flush=True)
                    else:break
            finally:panel.shutdown()
        threading.Thread(target=listen,daemon=True).start()
    else:
        print('Prizma Admin запущена на этом Mac. Для выхода нажмите Ctrl+C.',flush=True)
        subprocess.run(['/usr/bin/open',panel.enter()],check=True)
    try:
        panel.serve_forever(poll_interval=.2)
    except KeyboardInterrupt:
        pass
    finally:
        panel.server_close()

if __name__=='__main__':
    os.umask(0o077)
    parser=argparse.ArgumentParser()
    parser.add_argument('--bridge',action='store_true')
    params=parser.parse_args()
    try:
        device=Device.configured()
    except (ValueError,KeyError,OSError,DeviceError):
        sys.exit('Нет настроенного профиля. Укажите адрес, личный ключ SSH и доверенный файл known_hosts.')
    serve(Panel(device),params.bridge)
