"""Headless Mac test, real Moonlight handshake, VideoToolbox and TLS WebSocket control."""

import argparse
import ctypes as c
import http.client as http
import json
import os
import secrets
import ssl
import subprocess
import sys
import time
import uuid
import xml.etree.ElementTree as ET
from pathlib import Path
from urllib.parse import urlencode

p = argparse.ArgumentParser()
p.add_argument("host")
p.add_argument("modes", nargs="+", choices=["pair", "ml", "hy", "live"])
p.add_argument("--identity", required=True)
p.add_argument("--known-hosts", required=True)
p.add_argument("--seconds", type=float, default=10)
p.add_argument("--label", default="trial")
args = p.parse_args()
host = args.host
priv = Path("build/private")
L = c.CDLL("./build/probe.dylib")
S = c.c_char_p
U = c.c_uint32
V = c.c_void_p
Int = c.c_int


def sig(name, ret, *args):
    f = getattr(L, name)
    f.restype = ret
    f.argtypes = args
    return f


def now():
    return time.clock_gettime_ns(time.CLOCK_MONOTONIC) // 1000


def tls(cert, client=True):
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)
    ctx.check_hostname = False
    ctx.load_verify_locations(cadata=cert.decode())
    # Paired host certificate is its own trust anchor.
    ctx.verify_flags |= ssl.VERIFY_X509_PARTIAL_CHAIN
    if client:
        ctx.load_cert_chain(priv / "mac.crt", priv / "mac.key")
    return ctx


def fetch(path, cert=None):
    con = (
        http.HTTPSConnection(host, 47984, context=tls(cert), timeout=15)
        if cert
        else http.HTTPConnection(host, 47989, timeout=15)
    )
    try:
        con.connect()
        if cert and con.sock.getpeercert(True) != ssl.PEM_cert_to_DER_cert(
            cert.decode()
        ):
            raise ValueError("host pin")
        con.request("GET", path)
        r = con.getresponse()
        raw = r.read()
        if r.status != 200:
            raise RuntimeError(path.split("?")[0], r.status)
        return raw
    finally:
        con.close()


if not (priv / "uid").exists():
    (priv / "uid").write_text(secrets.token_hex(8))
uid = (priv / "uid").read_text()


def request(path, cert=None, **kw):
    tree = ET.fromstring(
        fetch(
            "/"
            + path
            + "?"
            + urlencode(dict(uniqueid=uid, uuid=str(uuid.uuid4()), **kw)),
            cert,
        )
    )
    if tree.get("status_code") not in [None, "200"]:
        raise RuntimeError(path, tree.get("status_code"))
    return tree


class Pair(c.Structure):
    _fields_ = [(f, S) for f in ["pin", "cert", "key", "uid", "name", "version"]]


class Request(c.Structure):
    _fields_ = [
        ("path", S),
        ("query", S),
        ("https", c.c_bool),
        ("pem", S),
        ("timeout", U),
        ("content", S),
        ("body", V),
        ("size", c.c_size_t),
    ]


def pair():
    cfg = Pair(
        ("%04d" % secrets.randbelow(10000)).encode(),
        (priv / "mac.crt").read_bytes(),
        (priv / "mac.key").read_bytes(),
        uid.encode(),
        b"RM10Probe",
        request("serverinfo").findtext("appversion").encode(),
    )
    ctx = sig("LiAllocatePairingContext", V, c.POINTER(Pair))(c.byref(cfg))
    if not ctx:
        raise RuntimeError("pairing init")
    try:
        prev = None
        verified = None
        approved = False
        for _ in range(12):
            r = c.POINTER(Request)()
            status = sig(
                "LiNextPairingStep",
                Int,
                V,
                c.POINTER(c.POINTER(Request)),
                S,
                c.c_size_t,
            )(ctx, c.byref(r), prev, len(prev or b""))
            if status == 0 and verified:
                (priv / "server.pem").write_bytes(verified)
                print("Moonlight PIN and mutual TLS OK", flush=True)
                return
            if status != 1:
                raise RuntimeError("Pairing", status)
            try:
                q = r.contents
                if b"getservercert" in (q.query or b"") and not approved:
                    subprocess.run(
                        [
                            sys.executable,
                            "deploy.py",
                            "pin",
                            host,
                            "--identity",
                            args.identity,
                            "--known-hosts",
                            args.known_hosts,
                        ],
                        input=cfg.pin + b"\n",
                        check=True,
                    )
                    approved = True
                if q.https:
                    verified = q.pem
                prev = fetch(
                    q.path.decode() + "?" + (q.query or b"").decode(),
                    q.pem if q.https else None,
                )
            finally:
                sig("LiFreeHttpRequestData", None, V)(r)
        raise RuntimeError("Too many pairing steps")
    finally:
        sig("LiFreePairingContext", None, V)(ctx)


def moon(seconds):
    pem = (priv / "server.pem").read_bytes()
    info = request("serverinfo", pem)
    apps = request("applist", pem)
    app = apps.findtext(".//App/ID")
    if not app:
        raise ValueError("app list")
    key = os.urandom(16)
    kid = secrets.randbits(30)
    game = request(
        "launch",
        pem,
        appid=app,
        mode="1920x1080x60",
        additionalStates=1,
        sops=0,
        rikey=key.hex(),
        rikeyid=kid,
        localAudioPlayMode=0,
        surroundAudioInfo=196610,
        corever=1,
    )
    active = False
    try:
        params = (
            host.encode(),
            info.findtext("appversion").encode(),
            info.findtext("GfeVersion").encode(),
            game.findtext("sessionUrl0").encode(),
            int(info.findtext("ServerCodecModeSupport")),
            key,
            kid,
        )
        err = sig("connect_ml", Int, S, S, S, S, Int, S, U)(*params)
        if err:
            raise RuntimeError("LiStartConnection", err)
        active = True
        until = time.monotonic() + seconds
        while time.monotonic() < until and L.alive():
            time.sleep(0.05)
    finally:
        if active:
            n = L.stop_ml()
        request("cancel", pem)
    if n < 5:
        raise RuntimeError("Not enough decoded HEVC frames")


def bench_con():
    return http.HTTPSConnection(
        host, 48375, context=tls((priv / "bench.crt").read_bytes(), False), timeout=5
    )


def bench_req(con, path):
    con.request(
        "GET",
        "/" + path,
        headers={"Authorization": (priv / "token").read_text().strip()},
    )
    r = con.getresponse()
    if r.status != 200:
        raise RuntimeError("fixture response", r.status)
    return r.read()


def sample():
    con = bench_con()
    samples = []
    bench_req(con, "clock")
    for i in range(36):
        a = now()
        b = int(bench_req(con, "clock"))
        d = now()
        samples.append([d - a, b - (a + d) / 2, (a + d) / 2])
        time.sleep(0.001)
    con.close()
    return sorted(samples)[:5]


def hybrid(seconds):
    from websockets.sync.client import connect

    direct = sig("direct", Int, S, Int, Int)
    with connect(
        "wss://" + host + ":48375/video",
        ssl=tls((priv / "bench.crt").read_bytes(), False),
        additional_headers={"Authorization": (priv / "token").read_text().strip()},
        close_timeout=0.2,
        proxy=None,
        compression=None,
        max_size=9 << 20,
    ) as ws:
        until = None
        i = nv = 0
        while until is None or time.monotonic() < until:
            data = ws.recv(3)
            if until is None:
                until = time.monotonic() + seconds
            assert data[0] == 2
            if data[11] == 72:
                if direct(data[12:], len(data) - 12, i):
                    raise RuntimeError("VT failed")
            else:
                if data[11] != 78:
                    raise ValueError("invalid DHY2 frame")
                nv += 1
            i += 1
        print("Hybrid received", i, "NV12", nv, "HEVC", i - nv, flush=True)
        if nv > i * 0.1:
            raise RuntimeError("Motion test requires sustained HEVC")


for num, mode in enumerate(args.modes):
    if mode == "pair":
        pair()
        continue
    base = Path("build") / (args.label + "-" + str(num) + "-" + mode)
    if mode != "live":
        first = sample()
    sig("recording", None, S, Int)(
        str(base.with_suffix(".client")).encode(), mode != "live"
    )
    try:
        if mode == "hy":
            hybrid(args.seconds)
        else:
            moon(args.seconds)
    finally:
        L.reset_decoder()
    if mode != "live":
        second = sample()
        con = bench_con()
        base.with_suffix(".server").write_bytes(bench_req(con, mode))
        con.close()
        base.with_suffix(".clock").write_text(json.dumps([first, second]))
    print(mode, "complete", flush=True)
    time.sleep(0.45)
