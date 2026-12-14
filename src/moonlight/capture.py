"""Build an opt-in capture variant, leaving the stock Hybrid tree unchanged."""

import shutil
import subprocess
from pathlib import Path

d = Path("build/variant")
d.mkdir(parents=True, exist_ok=True)
for name in ("capture.patch", "build-capture.sh"):
    shutil.copyfile("../direct-hybrid/" + name, d / name)
for p in Path("../direct-hybrid/device").iterdir():
    if p.suffix in (".c", ".h"):
        (d / "device").mkdir(exist_ok=True)
        shutil.copyfile(p, d / "device" / p.name)
sh = d / "build-capture.sh"
sh.write_text(sh.read_text().replace('root="$here/../.."', 'root="$here/../../../.."'))
src = d / "device/pipeline.c"
text = src.read_text().replace(
    "#include <errno.h>", "#include <errno.h>\n#include <sys/stat.h>"
)
text = text.replace("int started, moving,", "int moon, started, moving,")
marker = "    *key=!s->started || request || s->seq==UINT32_MAX;"
assert text.count(marker) == 1
src.write_text(
    text.replace(
        marker,
        marker
        + """
    // Lease is refreshed by the authenticated source. Never force HEVC after
    // loss of demand, a killed source, or a stalled session.
    struct stat st;
    int active = 0;
    if (((w==1920 && h==1080) || (w==2560 && h==1440)) && stride==w &&
        !stat("/run/rm10-moonlight/state/hdmi.lease", &st)) {
        struct timespec rt;
        clock_gettime(CLOCK_REALTIME,&rt);
        int64_t delta=(rt.tv_sec-st.st_mtim.tv_sec)*1000000000LL+rt.tv_nsec-st.st_mtim.tv_nsec;
        active=delta>=0 && delta<750000000;
    }
    if (active) {
        *key = request || !s->moon;
        if (start_video(s,now)) return -1;
        s->moon=1;
        out[0]='H';
        int bytes=ve_frame_dma(s->video,data,s->tiles->bytes,out+1,MAX_ACCESS-1,*key,fd,imported);
        return bytes>0 ? bytes+1 : -1;
    }
    if (s->moon) {
        s->moon=s->started=s->moving=0;
        s->pressure_until=s->last_change=0;
        *key=1;
    }""",
    )
)
# A key frame creates a full exact snapshot on returning to Hybrid.
subprocess.run(["sh", str(sh), str(Path("build").resolve())], check=True)
