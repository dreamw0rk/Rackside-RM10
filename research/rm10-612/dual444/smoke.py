from pathlib import Path
import os
import subprocess as sp
import json
import base64
import re


def hevc(h, cr):
    return sp.check_output(
        f"ffmpeg -loglevel error -f lavfi -i color=c={cr}:s=1920x{h} -frames:v 1 -c:v hevc_videotoolbox -b:v 20M -f hevc pipe:1".split()
    )


def sei(body):
    size = len(body) + 20 + 203
    payload = (
        b"\x00\x00\x00\x01\x50\x01\x05"
        + b"\xff" * (size // 255)
        + bytes([size % 255])
        + bytes.fromhex("3245c57371b642839aa6313232485603")
    )
    for byte in b"\0\0\0\1" + b"\xff" * 127 + b"\x0f" + bytes(75) + body:
        if byte <= 3 and payload.endswith(b"\0\0"):
            payload += b"\3"
        payload += bytes([byte])
    return payload + b"\x80"


parts = [b"\0\0\0\1" + a for a in re.split(b"\0\0\0?\1", hevc(1080, "gray")) if a]
refs = [next(a for a in parts if a[4] >> 1 == n) for n in (32, 33, 34)]
refs.append(b"".join(a for a in parts if a[4] >> 1 < 32) + sei(hevc(1080, "silver")))
args = {"sample": [base64.b64encode(s).decode() for s in refs]}
app = os.environ.get(
    "EXE",
    str(Path.home() / "Applications/Moonlight RM10.app/Contents/MacOS/Moonlight RM10"),
)
r = sp.run(
    [app, "--rm10-measure"],
    input=json.dumps(args).encode(),
    capture_output=True,
    timeout=20,
)
rows = [
    x[5:].decode()
    for x in r.stdout.splitlines()
    if re.fullmatch(rb"RM10 [A-Z] \d+ \d+ \d+", x)
]
print(r.returncode, [(k, sum(x[0] == k for x in rows)) for k in "RDQGPS"])
for k in "DQGP":
    print(
        k,
        [
            sum(
                x.startswith(k + " ")
                and i <= int(x.split()[1]) < i + 60
                and int(x.split()[3]) % 2
                for x in rows
            )
            for i in (1, 61, 121)
        ],
    )
if r.returncode or len(rows) < 190:
    print(r.stderr.decode(errors="replace")[-650:])
Path("pattern.rows").write_text("\n".join(rows) + "\n")
for k in "DQG":
    ids = [
        int(x.split()[1])
        for x in rows
        if x.startswith(k + " ") and int(x.split()[3]) % 2
    ]
    if (
        r.returncode
        or not ids
        or min(ids) > 10
        or any(61 <= i < 121 for i in ids)
        or max(ids) < 176
    ):
        raise RuntimeError("Menu or texture test failed at " + k)
