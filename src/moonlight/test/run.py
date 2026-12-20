"""Mac probe and optional viewer, real Moonlight handshake, VideoToolbox and TLS WebSocket control."""

import argparse
import base64
import re
import contextlib
import ctypes as c
import http.client as http
import json
import os
import secrets
import ssl
import subprocess
import struct
from concurrent.futures import ThreadPoolExecutor
import sys
import time
import uuid
import xml.etree.ElementTree as ET
from pathlib import Path
from urllib.parse import urlencode

p = argparse.ArgumentParser()
p.add_argument("host")
p.add_argument("modes", nargs="+", choices=["pair", "ml", "hy", "ws", "live"])
p.add_argument("--identity")
p.add_argument("--known-hosts")
p.add_argument("--display", action="store_true", help="Open the 2304×1440 adaptive Mac viewer")
p.add_argument("--seconds", type=float, default=10)
p.add_argument("--label", default="trial")
p.add_argument(
    "--pointer-check",
    action="store_true",
    help="Move the pointer near screen centre once, with no clicks or scrolling, in a live test only",
)
p.add_argument(
    "--pointer-timing",
    action="store_true",
    help="Opt-in motion check between two central points on an idle desktop. No clicks.",
)
p.add_argument(
    "--qhd",
    action="store_true",
    help="Request 2560x1440 and check actual VideoToolbox output",
)
p.add_argument("--mbps", type=int, default=20, choices=range(1, 61), metavar="1..60")
p.add_argument(
    "--synthetic-quality",
    action="store_true",
    help="Keep HEVC from authenticated 1440p pattern tests for offline analysis",
)
p.add_argument(
    "--mac",
    choices=(2304, 1920),
    type=int,
    help="16:10 width (1920 only for live HDMI)",
)
p.add_argument(
    "--resume-from",
    type=int,
    choices=range(1, 61),
    metavar="1..60",
    help="Start live at this Mbps then reconnect via /resume at --mbps",
)
p.add_argument("--color-chart", action="store_true",
               help="Measure only a fullscreen RM10 chart on the HDMI source. No video is saved.")
p.add_argument("--enhanced", type=Path, help="Measure the separate Moonlight RM10 binary")
p.add_argument("--external-receiver", action="store_true", help="Pipe HEVC units from the paired test receiver to --enhanced")
p.add_argument("--toggle", action="store_true", help="Use base color in the middle third of the trial")
args = p.parse_args()
if (args.toggle or args.external_receiver) and not args.enhanced:
    p.error("--toggle and --external-receiver require --enhanced")
if args.enhanced:
    if (args.display or args.modes != ["live"] or args.mac not in (None,2304) or args.qhd or args.mbps != 60
            or args.color_chart or args.resume_from or args.pointer_timing or args.pointer_check
            or args.synthetic_quality or not float(args.seconds).is_integer()
            or not 3 <= args.seconds <= 90 or not args.enhanced.is_file()):
        p.error("--enhanced needs one live 1080p or --mac 2304 --mbps 60 run for 3 to 90 seconds")
elif args.display:
    if (args.modes != ["live"] or args.mac != 2304 or args.color_chart or args.resume_from
            or args.pointer_timing or args.pointer_check or args.synthetic_quality):
        p.error("--display needs one live --mac 2304 session, without automated input or recording")
elif not args.identity or not args.known_hosts:
    p.error("probe runs need --identity and --known-hosts")
if args.color_chart and (args.modes != ["live"] or args.mac != 2304 or args.pointer_check
                         or args.pointer_timing or args.resume_from or args.seconds < 3):
    p.error("--color-chart requires one live --mac 2304 session, at least 3 seconds, no input")
if args.resume_from and (
    args.modes != ["live"] or args.pointer_check or args.pointer_timing
):
    p.error("--resume-from requires one live run with no input")
if args.mac and (args.qhd or (args.mac == 1920 and args.modes != ["live"])):
    p.error("--mac conflicts with --qhd and 1920x1200 needs live HDMI")
resolution = (
    (args.mac, args.mac * 10 // 16)
    if args.mac
    else ((2560, 1440) if args.qhd else (1920, 1080))
)
if args.synthetic_quality and (
    not set(args.modes) <= {"ml", "ws", "hy"} or resolution[1] != 1440
):
    p.error("Quality capture requires an isolated 1440p synthetic fixture")
if args.mbps != 20 and "hy" in args.modes:
    p.error("Hybrid reference is fixed at 20 Mbps")
if args.pointer_timing and (args.pointer_check or args.modes != ["live"]):
    p.error("--pointer-timing requires a single live test without --pointer-check")
if args.pointer_check and args.modes != ["live"]:
    p.error("--pointer-check requires a single live test")
host = args.host
priv = Path("build/private")
L = None if args.enhanced and not args.external_receiver else c.CDLL("./build/probe.dylib")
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


if (args.display or args.enhanced) and not all((priv / name).is_file() for name in ("uid", "server.pem", "mac.crt", "mac.key")):
    p.error("Missing local Moonlight pairing")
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


def surface():
    size = L.decoded_width(), L.decoded_height()
    expected = resolution
    if size != expected:
        raise RuntimeError(
            "Pointer test requires matching HDMI and client", size, expected
        )
    return size


def measure_pointer():
    w, h = surface()
    x, y = w // 2, h // 2
    step = round(64 * 1920 / w)
    short = c.c_short
    absolute = sig("LiSendMousePositionEvent", Int, short, short, short, short)
    delta = sig("LiSendMouseMoveEvent", Int, short, short)
    result = sig("pointer_result", c.c_uint64)
    if absolute(x - 32, y, w, h):
        raise RuntimeError("Cannot position cursor")
    time.sleep(0.45)
    L.pointer_watch()
    time.sleep(0.4)
    if L.pointer_background():
        raise RuntimeError("Desktop changing at both sample points")
    values = []
    for i in range(10):
        if not L.alive():
            break
        right = i % 2 == 0
        L.pointer_arm()
        rc = (
            absolute(x + 32 if right else x - 32, y, w, h)
            if i < 4
            else delta(step if right else -step, 0)
        )
        if rc:
            raise RuntimeError("Mouse send failed")
        time.sleep(0.36 + i * 0.003)
        us = result()
        values.append(round(us / 1e3, 2) if us else None)
    print(
        "Motion to decoded HDMI (ms)",
        values,
        "other paired changes",
        L.pointer_background(),
        flush=True,
    )
    if len(values) != 10 or not all(values):
        raise RuntimeError("Some changes not observed")


def moon(seconds):
    pem = (priv / "server.pem").read_bytes()
    info = request("serverinfo", pem)
    if info.findtext("currentgame") != "0" or not info.findtext("state", "").endswith(
        "_FREE"
    ):
        raise RuntimeError(
            "Viewer already connected or status unknown. Leaving it alone."
        )
    apps = request("applist", pem)
    app = apps.findtext(".//App/ID")
    if not app:
        raise ValueError("app list")
    with contextlib.ExitStack() as session:
        stream(
            session, info, app, pem, seconds, args.resume_from or args.mbps, "launch"
        )
        if args.resume_from:
            check_target(args.resume_from)
            sig("recording", None, S, Int)(
                str(base.with_suffix(".resumed")).encode(), 0
            )
            stream(session, info, app, pem, seconds, args.mbps, "resume")
            check_target(args.mbps)


def check_target(mbps):
    data = subprocess.check_output(
        [
            "ssh",
            "-o",
            "BatchMode=yes",
            "-o",
            "StrictHostKeyChecking=yes",
            "-o",
            "UserKnownHostsFile=" + args.known_hosts,
            "-i",
            args.identity,
            "root@" + host,
            "od -An -N4 -tu4 /run/rm10-moonlight/state/hdmi.lease",
        ],
        timeout=8,
    )
    if int(data) != mbps * 1000:
        raise RuntimeError("Stale HDMI encoder target", mbps)
    print("Verified encoder lease", mbps, "Mbps", flush=True)


def measure_pipe(payload, key, mbps):
    """Test rendering independently of the app's own network connection."""
    sink = sig("metal_sink", Int, Int)
    connect = sig("connect_ml", Int, S, S, S, S, Int, S, U, Int, Int, Int)
    cmd = [str(args.enhanced), "--rm10-pipe"]
    with ThreadPoolExecutor(max_workers=1) as reader, subprocess.Popen(
        cmd, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL
    ) as proc:
        events = reader.submit(proc.stdout.read)
        active = False
        try:
            proc.stdin.write(struct.pack("<III", 0x524D3130, payload["seconds"], args.toggle))
            proc.stdin.flush()
            if sink(proc.stdin.fileno()):
                raise RuntimeError("Unable to open renderer pipe")
            err = connect(host.encode(), payload["version"].encode(), payload["gfe"].encode(),
                          payload["url"].encode(), payload["modes"], key, payload["kid"],
                          *resolution, mbps * 1000)
            if err:
                raise RuntimeError("LiStartConnection", err)
            active = True
            until = time.monotonic() + payload["seconds"]
            while time.monotonic() < until and L.alive() and proc.poll() is None:
                time.sleep(0.02)
        finally:
            if active:
                L.stop_ml()
            sink(-1)
            proc.stdin.close()
            try:
                proc.wait(timeout=5)
            except subprocess.TimeoutExpired:
                proc.kill()
                proc.wait()
        return subprocess.CompletedProcess(cmd, proc.returncode, events.result())


def stream(session, info, app, pem, seconds, mbps, endpoint):
    key = os.urandom(16)
    kid = secrets.randbits(30)
    game = request(
        endpoint,
        pem,
        appid=app,
        mode="%dx%dx60" % resolution,
        additionalStates=1,
        sops=0,
        rikey=key.hex(),
        rikeyid=kid,
        localAudioPlayMode=0,
        surroundAudioInfo=196610,
        corever=1,
    )
    if endpoint == "launch":
        session.callback(request, "cancel", pem)
    if args.enhanced:
        # The app reads ephemeral session information on stdin, never argv or disk.
        payload = dict(host=host, version=info.findtext("appversion"),
                       gfe=info.findtext("GfeVersion"), url=game.findtext("sessionUrl0"),
                       modes=int(info.findtext("ServerCodecModeSupport")), kid=kid,
                       key=base64.b64encode(key).decode("ascii"), seconds=int(seconds),
                       toggle=args.toggle)
        if args.external_receiver:
            app_run = measure_pipe(payload, key, mbps)
        else:
            app_run = subprocess.run([str(args.enhanced), "--rm10-measure"],
                                     input=json.dumps(payload).encode(), capture_output=True,
                                     timeout=seconds + 28)
        rows = [v for v in app_run.stdout.splitlines()
                if re.fullmatch(rb"RM10 [RQDGPSETLBMVH] [0-9]+ [0-9]+ [0-9]+", v)]
        base.with_suffix(".metal").write_bytes(b"".join(v[5:] + b"\n" for v in rows))
        counts = {chr(k): sum(v[5] == k for v in rows) for k in b"RDQGPS"}
        print("Enhanced", app_run.returncode, counts, flush=True)
        if app_run.returncode or not counts["D"] or not counts["Q"]:
            raise RuntimeError("Incomplete Metal trial", app_run.returncode)
        return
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
            *resolution,
            mbps * 1000,
        )
        err = sig("connect_ml", Int, S, S, S, S, Int, S, U, Int, Int, Int)(*params)
        if err:
            raise RuntimeError("LiStartConnection", err)
        active = True
        viewer_closed = False
        until = time.monotonic() + seconds
        sent = False
        while time.monotonic() < until and L.alive():
            if args.pointer_timing and not sent and L.decoded_count() >= 20:
                measure_pointer()
                sent = True
            if args.pointer_check and not sent and L.decoded_count() >= 20:
                short = c.c_short
                abs_move = sig(
                    "LiSendMousePositionEvent", Int, short, short, short, short
                )
                delta = sig("LiSendMouseMoveEvent", Int, short, short)
                w, h = surface()
                if abs_move(w // 2, h // 2, w, h):
                    raise RuntimeError("Absolute mouse send failed")
                time.sleep(0.07)
                for dx in (3, -3):
                    if delta(dx, 0):
                        raise RuntimeError("Relative mouse send failed")
                    time.sleep(0.07)
                sent = True
                print("Pointer motion sent (absolute and relative)", flush=True)
            if args.display:
                result = L.viewer_pump()
                if result < 0:
                    raise RuntimeError("Display update failed")
                if not result:
                    viewer_closed = True
                    break
                time.sleep(0.001)
            else:
                time.sleep(0.05)
        if (args.pointer_check or args.pointer_timing) and not sent:
            raise RuntimeError("No mouse test sent")
    finally:
        if active:
            if args.display:
                sig("viewer_release", None)()
            n = L.stop_ml()
    pixels = L.decoded_width(), L.decoded_height()
    print("Native decoded pixels %dx%d" % pixels, flush=True)
    if viewer_closed and n < 5:
        return
    if pixels != resolution:
        raise RuntimeError("Requested and actual HDMI/decoder sizes differ", pixels)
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


def direct_stream(mode, seconds):
    from websockets.sync.client import connect

    direct = sig("direct", Int, S, Int, Int)
    with connect(
        "wss://"
        + host
        + ":48375/video?"
        + urlencode(dict(mode=mode, width=resolution[0], kbps=args.mbps * 1000)),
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
        if (L.decoded_width(), L.decoded_height()) != resolution:
            raise RuntimeError("Wrong decoded resolution for " + mode)
        print(mode, "received", i, "NV12", nv, "HEVC", i - nv, flush=True)
        if nv > i * 0.1:
            raise RuntimeError("Motion test requires sustained HEVC")


for num, mode in enumerate(args.modes):
    if mode == "pair":
        pair()
        continue
    base = Path("build") / (args.label + "-" + str(num) + "-" + mode)
    if args.enhanced:
        if base.with_suffix(".metal").exists():
            raise FileExistsError(base.with_suffix(".metal"))
        moon(args.seconds)
        continue
    if mode != "live":
        first = sample()
    sig("recording", None, S, Int)(
        None if args.display else str(base.with_suffix(".client")).encode(), mode != "live"
    )
    if args.display and sig("viewer_open", Int)():
        p.error("Cannot open the SDL2 video window")
    try:
        if args.synthetic_quality and L.start_fixture():
            raise RuntimeError("Cannot allocate synthetic buffer")
        if mode in ("ws", "hy"):
            direct_stream(mode, args.seconds)
        else:
            if args.color_chart:
                sig("enable_chart", None)()
            moon(args.seconds)
            if args.color_chart:
                from color_chart import identify
                values = (c.c_ubyte * 72)()
                if not sig("chart_read", Int, V)(values):
                    raise RuntimeError("A stable RM10 color chart was not detected.")
                print("SDR chart", json.dumps(identify(values)), flush=True)
        if mode != "live":
            second = sample()
            con = bench_con()
            server = bench_req(con, mode)
            base.with_suffix(".board").write_bytes(bench_req(con, mode + ".board"))
            if mode == "ml":
                base.with_suffix(".ingress").write_bytes(bench_req(con, "ingress"))
            con.close()
            base.with_suffix(".server").write_bytes(server)
            base.with_suffix(".clock").write_text(json.dumps([first, second]))
            if args.synthetic_quality:
                if not server or sig("finish_fixture", Int, S)(
                    str(base.with_suffix(".hevc")).encode()
                ):
                    raise RuntimeError("Synthetic recording failed")
    finally:
        if args.display:
            sig("viewer_close", None)()
        L.reset_decoder()
    print(mode, "complete", flush=True)
    time.sleep(0.45)
