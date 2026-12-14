"""Byte-check all lossless intervals. Decode the HEVC burst independently."""
import argparse
from collections import Counter
import json
from pathlib import Path
import struct
import subprocess
import sys

HERE = Path(__file__).resolve().parent
NATIVE = HERE.parents[2]/"research/nv12/stream"
sys.path.insert(0, str(NATIVE))
from bench import quality, score
import nvt
from scenes import FPS, W, H
from replay import sequence, qhd_sequence


def analyze(base, stream, qhd=False):
    width, height = (2560, 1440) if qhd else (W, H)
    size = width*height*3//2
    source = qhd_sequence if qhd else sequence
    end_motion = 54 if qhd else 359
    lib = nvt.library(NATIVE/"build/tiles.dylib")
    stages = ("still","pointer","scroll","drag","settled","fade","final")
    sizes, counts = Counter(), Counter()
    transitions, refs = [], []
    hevc = bytearray()
    mode = raw = None
    verified = 0
    with nvt.Receiver(lib,width,height,32) as decoder:
        for i, expected in source(base):
            idx, length, _ = struct.unpack("<III",nvt.read_exact(stream,12))
            nvt.check(i == idx and length < 14 << 20, "Invalid test packet")
            msg = nvt.read_exact(stream,length)
            if qhd:
                phase = "still" if not i else "scroll" if i<25 else "fade" if i<55 else "final"
            else:
                phase = stages[i//60]
            sizes[phase] += length
            if msg:
                op, key, marker = msg[:3]
                nvt.check(op == 1 and key in (0,1) and marker in b"NH", "Wire format error")
                if mode != marker:
                    nvt.check(key,"Transition lacks key")
                    mode = marker
                    transitions.append([i,chr(mode)])
                counts[chr(mode)] += 1
                if mode == ord("N"):
                    pts, raw = decoder.decode(msg[3:])
                    nvt.check(pts == int(i/FPS*1e6),"Non-matching timestamp")
                else:
                    hevc.extend(msg[3:])
                    refs.append(expected)
            if mode == ord("N"):
                nvt.check(raw==expected, f"NV12 mismatch at {i}")
                verified += 1
    nvt.check(not stream.read(1), "Unexpected trailing frames")
    # Desktop motion can now cause a separate HEVC interval before the fade.
    nvt.check(transitions and transitions[0] == [0,"N"] and
              transitions[-1][1] == "N" and any(k=="H" for _,k in transitions),
              "Missing codec transition")
    nvt.check(end_motion < transitions[-1][0] < end_motion+16, "Exact restoration delayed")
    nvt.check(0 < len(refs) <= 190, "Unexpected HEVC length")
    pixels = subprocess.check_output(["ffmpeg","-v","error","-xerror","-err_detect","explode",
                                      "-f","hevc","-i","pipe:0","-fps_mode","passthrough",
                                      "-pix_fmt","nv12","-f","rawvideo","-"],input=hevc)
    nvt.check(len(pixels)==len(refs)*size, "HEVC decode count mismatch")
    stats = Counter()
    for i, raw in enumerate(refs):
        stats.update(quality(raw,pixels[i*size:(i+1)*size], width, height))
    return dict(dimensions=[width,height], fps=FPS, input_frames=67 if qhd else 420, video_packets=counts,
                lossless_verified=verified, transitions=transitions, bytes=sizes,
                desktop_bytes=sum(sizes[k] for k in stages[:5]), total_bytes=sum(sizes.values()),
                hevc=score(stats,len(refs),width,height), restore_ms=round((transitions[-1][0]-end_motion)*1000/FPS,2))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("base",type=Path)
    parser.add_argument("packets",type=Path)
    parser.add_argument("--qhd", action="store_true")
    args = parser.parse_args()
    with args.packets.open("rb") as stream:
        print(json.dumps(analyze(args.base.read_bytes(),stream,args.qhd), indent=2))
