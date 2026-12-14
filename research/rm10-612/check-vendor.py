"""Compile GL.iNet's RM10 LT6911C translation unit in a configured 6.12 lab tree.

This is an API compatibility check, not a driver installation. Never registers
the vendor misc device or modifies the dtb, Makefile, .config or kernel image.
"""

import hashlib
from pathlib import Path
import subprocess
import sys
import tempfile

VERSION = "2aca60f2e7da3af1e87830a4143a62ced468ab2263c2fb9a7ea4fda6a8f35ce6"


def adapt(original):
    if hashlib.sha256(original).hexdigest() != VERSION:
        raise ValueError("unexpected gl-inet/kernel-6.1 lt6911uxc.c revision")
    src = original.decode().replace("\r\n", "\n")
    for old, new, n in [
        ("v4l2_subdev_get_try_format(sd, ", "v4l2_subdev_state_get_format(", 3),
        ("strlcpy(", "strscpy(", 3),
        (
            "lt6911c_g_frame_interval(struct v4l2_subdev *sd,",
            "lt6911c_g_frame_interval(struct v4l2_subdev *sd, struct v4l2_subdev_state *state,",
            1,
        ),
        ("\t.g_frame_interval = lt6911c_g_frame_interval,\n", "", 1),
        (
            "\t.get_fmt = lt6911c_get_fmt,",
            "\t.get_frame_interval = lt6911c_g_frame_interval,\n\t.get_fmt = lt6911c_get_fmt,",
            1,
        ),
        (
            "lt6911c_probe(struct i2c_client *client,\n\t\t\tconst struct i2c_device_id *id)",
            "lt6911c_probe(struct i2c_client *client)",
            1,
        ),
    ]:
        if src.count(old) != n:
            raise ValueError(old)
        src = src.replace(old, new)
    lab = Path(__file__).resolve().parent
    # Never run patch inside the kernel tree.
    with tempfile.TemporaryDirectory() as scratch:
        target = Path(scratch) / "rm10_vendor_check.c"
        target.write_text(src)
        subprocess.run(
            ["patch", "--batch", "--fuzz=0", "-s", target.name, str(lab / "gl-v4l2.patch")],
            cwd=scratch,
            check=True,
        )
        src = target.read_text()
    marker = '#include "rm10_gl_timings.h"'
    if src.count(marker) != 1:
        raise ValueError("missing V4L2 timing helpers")
    return src.replace(marker, (lab / "gl-timings.h").read_text())


if __name__ == "__main__":
    tree, vendor = map(Path, sys.argv[1:])
    src = adapt(vendor.read_bytes())
    if (
        tree / "include/config/kernel.release"
    ).read_text().strip() != "6.12.69-rm10-slice1":
        raise SystemExit("expected the configured RM10 trial tree")
    target = Path("drivers/media/i2c/rm10_vendor_check.c")
    with (tree / target).open("x") as out:
        out.write(src)
    try:
        subprocess.run(
            [
                "make",
                "ARCH=arm64",
                "KCFLAGS=-Werror",
                "LOCALVERSION=-rm10-slice1",
                str(target.with_suffix(".o")),
            ],
            cwd=tree,
            check=True,
        )
        print("Translation unit compiled. No driver was linked or loaded.")
        for op in ("query_dv_timings", "g_dv_timings", "g_input_status"):
            if f".{op} = rm10_{op}," not in src:
                raise ValueError(f"missing callback {op}")
            print(op, "compiled")
    finally:
        (tree / target).unlink()
