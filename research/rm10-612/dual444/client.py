"""Apply only to a separate checkout of Moonlight RM10 with the 422 integration."""

from pathlib import Path
import sys
import shutil

src = Path(sys.argv[1]) / "Limelight" / "Stream"
here = Path(__file__).resolve().parent
for name in (
    "Connection.m",
    "VideoDecoderRenderer.m",
    "RM10Controls.h",
    "RM10Measure.h",
    "RM10Pipe.h",
):
    p = src / name
    s = p.read_text()
    t = []
    for line in s.splitlines(True):
        if name.endswith(".h") or (
            "config.width==2304" in line or "_streamWidth==2304" in line
        ):
            line = (
                line.replace("2304", "1920")
                .replace("1440", "1080")
                .replace("4:2:2", "4:4:4")
            )
        t.append(line)
    if s == "".join(t):
        raise SystemExit(f"unexpected source revision {name}")
    p.write_text("".join(t))
for fn in ("wire.h", "planes.h", "RM10Color.h"):
    shutil.copyfile(here / fn, src / fn)
for fn in ("extension.h", "vt422.h"):
    shutil.copyfile(here.parent / "dual422" / fn, src / fn)
