#!/usr/bin/env python3
"""Compare time-matched uStreamer NV12 and Direct H.264 in their original 8-bit sample space."""
import argparse
import base64
import hashlib
import json
import math
from pathlib import Path
import re
import subprocess

import numpy as np

NV12 = int.from_bytes(b"NV12", "little")
AVC = int.from_bytes(b"H264", "little")


def require(ok, what):
    if not ok:
        raise ValueError(what)


def packet_id(p):
    return (p["width"], p["height"], p["grab_begin_ts"], p["grab_end_ts"])


def read_capture(f):
    header = json.loads(f.readline(256 * 1024))
    packets, samples = header["packets"], header["samples"]
    require(header["version"] == 1 and 1 <= len(packets) <= 180 and 1 <= len(samples) <= 2,
            "Unknown capture format or invalid packet count")
    width, height = packet_id(packets[0])[:2]
    require(0 < width <= 3840 and 0 < height <= 2160 and not (width % 2 or height % 2),
            "Expected even NV12 dimensions up to 3840x2160")
    require(packets[0]["key"] and all(
        p["online"] and p["format"] == AVC and packet_id(p)[:2] == (width, height)
        and 0 < p["size"] <= 8 << 20 and p["grab_begin_ts"] > 0
        and p["grab_end_ts"] > 0 for p in packets), "Expected live H.264 starting at an IDR")
    require(all(a["grab_end_ts"] < b["grab_end_ts"] for a, b in zip(packets, packets[1:])),
            "Nonmonotonic packet time")
    size = sum(p["size"] for p in packets)
    require(size <= 32 << 20, "Excessive encoded size")
    stream = f.read(size)
    require(len(stream) == size, "Truncated H.264")
    sources = {}
    for sample in samples:
        i, stride = sample["index"], sample["stride"]
        require(0 <= i < len(packets) and i not in sources and sample["online"]
                and sample["format"] == NV12 and packet_id(sample) == packet_id(packets[i]),
                "NV12 and H.264 are not the same capture")
        require(width <= stride <= 8192 and sample["size"] == stride * (height * 3 // 2),
                "Unsupported stride or plane layout")
        data = f.read(sample["size"])
        require(len(data) == sample["size"], "Truncated NV12")
        sources[i] = np.frombuffer(data, np.uint8).reshape(-1, stride)[:, :width].tobytes()
    require(not f.read(1), "Trailing capture data")
    return header, stream, sources


def decode(stream, packets, indices):
    # A memsink is a latest-frame buffer. A missing reference frame could bias the result.
    info = json.loads(subprocess.check_output([
        "ffprobe", "-v", "error", "-show_entries",
        "stream=width,height,has_b_frames,pix_fmt,profile,color_range,color_space:"
        "frame=pict_type,key_frame,pkt_size", "-of", "json", "-f", "h264", "pipe:0"
    ], input=stream))
    frames, video = info["frames"], info["streams"][0]
    w, h = packet_id(packets[0])[:2]
    require((video["width"], video["height"]) == (w, h) and video["pix_fmt"] == "yuv420p"
            and not video["has_b_frames"], "Unexpected dimensions, pixel format or frame reordering")
    require(len(frames) == len(packets) and all(
        int(f["pkt_size"]) == p["size"] and bool(f["key_frame"]) == p["key"]
        and f["pict_type"] == ("I" if p["key"] else "P") for f, p in zip(frames, packets)),
        "Access units do not match the capture")
    trace = subprocess.run(["ffmpeg", "-hide_banner", "-loglevel", "info", "-f", "h264",
                            "-i", "pipe:0", "-c:v", "copy", "-bsf:v", "trace_headers",
                            "-f", "null", "-"], input=stream, stderr=subprocess.PIPE, check=True).stderr
    nums = [int(n) for n in re.findall(rb'\bframe_num\s+[01]+\s*=\s*(\d+)', trace)]
    bits = re.search(rb'log2_max_frame_num_minus4\s+[01]+\s*=\s*(\d+)', trace)
    require(len(nums) == len(packets) and bits, "Expected one slice per frame and a readable SPS")
    modulus = 1 << (4 + int(bits[1]))
    for i, p in enumerate(packets):
        require(nums[i] == (0 if p["key"] else (nums[i-1] + 1) % modulus),
                f"Missing reference before frame {i}")
    select = "+".join(f"eq(n\\,{i})" for i in sorted(indices))
    decoded = subprocess.check_output([
        "ffmpeg", "-v", "error", "-xerror", "-err_detect", "explode", "-f", "h264",
        "-i", "pipe:0", "-vf", "select=" + select, "-fps_mode", "passthrough",
        "-pix_fmt", "nv12", "-f", "rawvideo", "pipe:1"
    ], input=stream)
    size = w*h*3//2
    require(len(decoded) == size*len(indices), "Unexpected number of decoded bytes")
    return video, {i: decoded[k*size:(k+1)*size] for k, i in enumerate(sorted(indices))}


def edge_mask(y):
    # Both sides of each strong horizontal/vertical transition, defined on the source alone.
    mask = np.zeros(y.shape, bool)
    vert = np.abs(np.diff(y, axis=0)) >= 32
    horiz = np.abs(np.diff(y, axis=1)) >= 32
    mask[:-1] |= vert
    mask[1:] |= vert
    mask[:, :-1] |= horiz
    mask[:, 1:] |= horiz
    return mask


def stats(diff):
    if not diff.size:
        return None
    mse = np.mean(np.square(diff, dtype=np.float64))
    return {
        "samples": diff.size, "psnr_db": 10 * math.log10(255**2/mse) if mse else None,
        "mae": float(diff.mean()), "p95": float(np.percentile(diff, 95)),
        "max": int(diff.max()), "changed_pct": 100*float((diff != 0).mean()),
        "abs_ge_5_pct": 100*float((diff >= 5).mean()),
        "abs_ge_10_pct": 100*float((diff >= 10).mean()),
    }


def measure(src, dec, w, h):
    a = np.frombuffer(src, np.uint8).reshape(-1, w).astype(np.int16)
    b = np.frombuffer(dec, np.uint8).reshape(-1, w).astype(np.int16)
    diff = np.abs(a-b)
    edges = edge_mask(a[:h])
    return {"Y": stats(diff[:h]), "edges": stats(diff[:h][edges]),
            "U": stats(diff[h:, ::2]), "V": stats(diff[h:, 1::2])}


def export_png(data, path, w, h, matrix):
    # The previews use identical assumptions. They are never read back for scoring.
    subprocess.run(["ffmpeg", "-nostdin", "-v", "error", "-f", "rawvideo", "-pix_fmt", "nv12",
                    "-s:v", f"{w}x{h}", "-i", "pipe:0", "-frames:v", "1", "-vf",
                    f"scale=in_range=tv:out_range=pc:in_color_matrix={matrix},format=rgb24",
                    "-f", "image2", "-update", "1", "-n", str(path)], input=data, check=True)


def report(folder, result):
    images = {}
    frames = []
    for row in result["frames"]:
        item = dict(row)
        for short, suffix in (("src", "source"), ("dec", "direct")):
            data = (folder / f"frame-{row['index']:03d}-{suffix}.png").read_bytes()
            item[short] = images.setdefault(data, len(images))
        frames.append(item)
    data = {k: result[k] for k in ("width", "height", "packet_count", "preview_matrix")}
    data["frames"] = frames
    data["png"] = ["data:image/png;base64," + base64.b64encode(p).decode() for p in images]
    template = Path(__file__).with_name("view.html").read_text(encoding="utf-8")
    (folder / "compare.html").write_text(
        template.replace("__CAPTURE_DATA__", json.dumps(data, allow_nan=False).replace("<", r"\u003c")),
        encoding="utf-8")


def compare(source, folder, matrix="bt709"):
    with source.open("rb") as f:
        header, stream, sources = read_capture(f)
    packets = header["packets"]
    w, h = packet_id(packets[0])[:2]
    video, decoded = decode(stream, packets, sources)
    folder.mkdir(mode=0o700, parents=True, exist_ok=False)
    (folder/"direct.h264").write_bytes(stream)
    rows = []
    for i, raw in sources.items():
        p = packets[i]
        name = f"frame-{i:03d}"
        (folder/(name+".nv12")).write_bytes(raw)
        for key, data in [("source", raw), ("direct", decoded[i])]:
            export_png(data, folder/(name+"-"+key+".png"), w, h, matrix)
        rows.append({"index": i, "type": "IDR" if p["key"] else "P",
                     "time_ms": round((p["grab_end_ts"]-packets[0]["grab_end_ts"])*1000, 3),
                     "access_unit_bytes": p["size"], "raw_sha256": hashlib.sha256(raw).hexdigest(),
                     **measure(raw, decoded[i], w, h)})
    result = {"width": w, "height": h, "state": header["state"], "stream": video,
              "packet_count": len(packets), "preview_matrix": matrix, "frames": rows}
    (folder/"capture.json").write_text(json.dumps(header, indent=2))
    (folder/"metrics.json").write_text(json.dumps(result, allow_nan=False, indent=2))
    report(folder, result)
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("capture", type=Path)
    parser.add_argument("output", type=Path, help="New, private directory outside the repository")
    parser.add_argument("--matrix", choices=("bt601", "bt709"), default="bt709")
    args = parser.parse_args()
    print(json.dumps(compare(args.capture, args.output, args.matrix), indent=2))
