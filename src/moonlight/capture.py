"""Build an opt-in capture variant, leaving the stock Hybrid tree unchanged."""

import os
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
shutil.copyfile("prefix.h", d / "device/prefix.h")
sh = d / "build-capture.sh"
sh.write_text(sh.read_text().replace('root="$here/../.."', 'root="$here/../../../.."'))
src = d / "device/pipeline.c"
text = src.read_text().replace(
    "#include <errno.h>", "#include <errno.h>\n#include <sys/stat.h>"
)
text = text.replace(
    '#include "venc.c"',
    '#define VE_HEVC_MAX_KBPS 60000\n#include <fcntl.h>\n#include <unistd.h>\n#include "venc.c"\n#include "prefix.h"',
)
text = text.replace(
    "int started, moving,",
    "ino_t moon_inode; int moon, moon_kbps, moon_rows, moon_early, started, moving,",
)
text = text.replace("s->video=ve_create(", "s->video=ve_create_parts(")
text = text.replace(
    "265,20000,0", "265,s->moon_kbps ? s->moon_kbps : 20000,0,s->moon_rows"
)
if os.environ.get("RM10_LAB_TIMING") == "1":
    text = "#define VE_LAB_TIMING 1\n" + text
    if os.environ.get("RM10_LAB_REFRESH") == "1":
        text = "#define VE_LAB_REFRESH 1\n" + text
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
    if (((w==1920 && (h==1080 || h==1200)) || ((w==2560 || w==2304) && h==1440)) && stride==w &&
        !stat("/run/rm10-moonlight/state/hdmi.lease", &st)) {
        struct timespec rt;
        clock_gettime(CLOCK_REALTIME,&rt);
        int64_t delta=(rt.tv_sec-st.st_mtim.tv_sec)*1000000000LL+rt.tv_nsec-st.st_mtim.tv_nsec;
        active=delta>=0 && delta<750000000;
    }
    if (active && (!s->moon || s->moon_inode!=st.st_ino)) {
        // The source atomically replaces the lease for every new session.
        // A heartbeat changes its timestamp only. Never read a FIFO or symlink.
        uint32_t kbps=0;
        int lease=open("/run/rm10-moonlight/state/hdmi.lease",
                       O_RDONLY|O_NOFOLLOW|O_CLOEXEC|O_NONBLOCK);
        struct stat info;
        active=lease>=0 && !fstat(lease,&info) && S_ISREG(info.st_mode)
            && info.st_ino==st.st_ino && info.st_size==sizeof(kbps)
            && read(lease,&kbps,sizeof(kbps))==sizeof(kbps) && kbps>=1000 && kbps<=60000;
        if (lease>=0) close(lease);
        if (active) {
            enum split_mode mode=split_mode_for_lease(w,h);
            int rows=mode==FRAME_WHOLE ? 0 : 23;
            s->moon_early=mode==FRAME_EARLY;
            if (s->moon_rows!=rows || (s->moon_kbps ? s->moon_kbps : 20000)!=(int)kbps) {
                ve_free(s->video);
                s->video=NULL;
            }
            s->moon=0;
            s->moon_rows=rows;
            s->moon_kbps=(int)kbps;
            s->moon_inode=st.st_ino;
        }
    }
    if (active) {
        *key = request || !s->moon;
        if (start_video(s,now)) return -1;
        s->moon=1;
        out[0]='H';
        int bytes=ve_frame_parts(s->video,data,s->tiles->bytes,out+1,MAX_ACCESS-1,*key,fd,imported,
                                 s->moon_early && !*key ? post_prefix : NULL, &now);
        // Release a waiting reader even when this is a forced IDR. The
        // payload stays whole and the wakeup carries only the timestamp.
        if (s->moon_early && *key) post_prefix(&now,NULL,0);
        return bytes>0 ? bytes+1 : -1;
    }
    if (s->moon) {
        if (s->moon_rows || s->moon_kbps!=20000) {
            ve_free(s->video);
            s->video=NULL;
        }
        s->moon_early=s->moon_rows=s->moon_kbps=0;
        s->moon=s->started=s->moving=0;
        s->pressure_until=s->last_change=0;
        *key=1;
    }""",
    )
)
# A key frame creates a full exact snapshot on returning to Hybrid.
subprocess.run(["sh", str(sh), str(Path("build").resolve())], check=True)
