"""Build an opt-in capture variant, leaving the stock Hybrid tree unchanged."""

import os
import shutil
import subprocess
from pathlib import Path


def once(source, original, variant):
    if source.count(original) != 1:
        raise RuntimeError(f"Unexpected Hybrid source near {original!r}")
    return source.replace(original, variant)


d = Path("build/variant")
d.mkdir(parents=True, exist_ok=True)
for name in ("capture.patch", "build-capture.sh"):
    shutil.copyfile("../direct-hybrid/" + name, d / name)
for p in Path("../direct-hybrid/device").iterdir():
    if p.suffix in (".c", ".h"):
        (d / "device").mkdir(exist_ok=True)
        shutil.copyfile(p, d / "device" / p.name)
for header in ("prefix.h", "direct-au.h"):
    shutil.copyfile(header, d / "device" / header)
sh = d / "build-capture.sh"
sh.write_text(once(sh.read_text(), 'root="$here/../.."', 'root="$here/../../../.."'))
# On-demand capture must also start without a browser or memsink client.
# Keep the stream-cache and the raw worker tests consistent.
sh.write_text(
    once(
        sh.read_text(),
        's="$src/src"',
        r"""s="$src/src"
python3 - "$s/ustreamer/stream.c" <<'DIRECT'
from pathlib import Path
import sys
p=Path(sys.argv[1])
s=p.read_text()
needle="|| (stream->raw_sink != NULL && atomic_load(&stream->raw_sink->has_clients))"
if s.count(needle)!=1: raise RuntimeError("Unexpected capture demand check")
p.write_text(s.replace(needle,needle+" || (stream->raw_sink && au_demand())"))
DIRECT""",
    )
)
patch = d / "capture.patch"
body = patch.read_text()
body = once(
    body,
    "if (us_memsink_server_check(sink,NULL)) {",
    "bool mirror=us_memsink_server_check(sink,NULL); if (mirror || au_demand()) {",
)
body = once(
    body, "publish(&capture,sink,&hw->raw)", "publish(&capture,sink,&hw->raw,mirror)"
)
patch.write_text(body)
cap = d / "device/capture.c"
body = once(
    cap.read_text(),
    '#include "pipeline.h"',
    '#include "pipeline.h"\n#include "direct-au.h"\nvoid au_mirror(Pipeline *,int);',
)
body = once(body, "const us_frame_s *src) {", "const us_frame_s *src, bool mirror) {")
body = once(
    body,
    "    int n=c->packet",
    "    if (c->pipe) au_mirror(c->pipe,mirror);\n    int n=c->packet",
)
body = once(
    body,
    "    dst.encode_end_ts=stamp();",
    """    dst.encode_end_ts=stamp();
    if (!mirror) {
        if (n<0) release_pipe(c);
        else c->request=0;
        return;
    }""",
)
cap.write_text(body)
src = d / "device/pipeline.c"
text = once(
    src.read_text(), "#include <errno.h>", "#include <errno.h>\n#include <sys/stat.h>"
)
text = once(
    text,
    '#include "venc.c"',
    '#define VE_DIRECT_AU 1\n#include "direct-au.h"\n#define VE_HEVC_MAX_KBPS 60000\n#include <fcntl.h>\n#include <unistd.h>\n#include "venc.c"\n#include "prefix.h"',
)
text = once(
    text,
    "int started, moving,",
    "AuLink au; int trace_au; ino_t moon_inode; int moon, moon_kbps, moon_rows, moon_early, started, moving,",
)
text = once(
    text,
    "void hy_free(Pipeline *s) {",
    """void au_mirror(Pipeline *s,int mirror) { s->au.mirror=mirror; }
void hy_free(Pipeline *s) {
    if (s) {
        au_close(&s->au);
        if(s->trace_au>=0)close(s->trace_au);
    }""",
)
text = once(
    text,
    "    if (!s) return NULL;",
    """    if (!s) return NULL;
    s->au.fd=s->trace_au=-1;""",
)
# Only the Moonlight variant may accept ultrawide. It never enters the
# browser tile path, including when its authenticated lease expires.
text = once(text, "w>2560 || h>1440", "(w>2560 && !(w==3440 && h==1440)) || h>1440")
text = once(text, "s->video=ve_create(", "s->video=ve_create_parts(")
text = once(
    text, "265,20000,0", "265,s->moon_kbps ? s->moon_kbps : 20000,0,s->moon_rows"
)
text = "#ifndef _GNU_SOURCE\n#define _GNU_SOURCE\n#endif\n" + text
if os.environ.get("RM10_LAB_TIMING") == "1":
    text = "#define VE_LAB_TIMING 1\n" + text
    if os.environ.get("RM10_LAB_REFRESH") == "1":
        text = "#define VE_LAB_REFRESH 1\n" + text
marker = "    *key=!s->started || request || s->seq==UINT32_MAX;"
src.write_text(
    once(
        text,
        marker,
        marker
        + """
    // Lease is refreshed by the authenticated source. Never force HEVC after
    // loss of demand, a killed source, or a stalled session.
    struct stat st;
    int active = 0;
    if (((w==1920 && (h==1080 || h==1200)) || ((w==2560 || w==2304 || w==3440) && h==1440)) && stride==w &&
        au_recent(&st)) active=1;
    if (active && (!s->moon || s->moon_inode!=st.st_ino)) {
        // The source atomically replaces the lease for every new session.
        // A heartbeat changes its timestamp only. Never read a FIFO or symlink.
        uint32_t kbps=0;
        int lease=open("/run/rm10-moonlight/state/hdmi.lease",
                       O_RDONLY|O_NOFOLLOW|O_CLOEXEC|O_NONBLOCK);
        struct stat info;
        active=lease>=0 && !fstat(lease,&info) && S_ISREG(info.st_mode)
            && info.st_ino==st.st_ino && (info.st_size==sizeof(kbps) || info.st_size==16)
            && read(lease,&kbps,sizeof(kbps))==sizeof(kbps) && kbps>=1000 && kbps<=60000;
        if (lease>=0) close(lease);
        if (active) {
            au_close(&s->au);
            if(s->trace_au>=0) close(s->trace_au);
            s->trace_au=-1;
            // Opt-in regular file prepared by the measurement harness. The
            // capture pipeline can restart or span several Moonlight sessions.
            if(lab_marker(ML_STATE "live-timing") && lab_marker(ML_STATE "live.ready")){
                int trace=open(ML_STATE "live.ready",O_WRONLY|O_APPEND|O_NONBLOCK|O_CLOEXEC|O_NOFOLLOW);
                struct stat meta;
                if(trace>=0 && !fstat(trace,&meta) && S_ISREG(meta.st_mode) &&
                   meta.st_uid==geteuid() && meta.st_nlink==1 && !(meta.st_mode & 077))
                    s->trace_au=trace;
                else if(trace>=0) close(trace);
            }
            struct sockaddr_un addr={.sun_family=AF_UNIX};
            s->au.enabled=au_address(st.st_ino,&addr);
            enum split_mode mode=split_mode_for_lease(w,h,s->au.enabled);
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
        au_begin(&s->au,st.st_ino,key,now,w,h);
        s->video->on_au=au_packet;
        int early=s->moon_early && s->au.enabled;
        s->video->on_split=early ? au_split : NULL;
        s->video->au_context=&s->au;
        out[0]='H';
        int bytes=ve_frame_parts(s->video,data,s->tiles->bytes,out+1,MAX_ACCESS-1,*key,fd,imported,
                                 s->moon_early && !early && !*key ? post_prefix : NULL, &now);
        s->video->on_au=NULL;
        s->video->on_split=NULL;
        if(early && bytes>0 && !s->au.partial) au_packet(&s->au,out+1,bytes);
        if(s->trace_au>=0 && s->au.ready && bytes>0){
            struct stat info;
            if(fstat(s->trace_au,&info) || info.st_size>(8<<20) ||
               dprintf(s->trace_au,"%llu %llu %d %d %d %d\\n",(unsigned long long)now,
                   (unsigned long long)s->au.ready,*imported,s->au.enabled,s->au.mirror,bytes)<0){
                close(s->trace_au);
                s->trace_au=-1;
            }
        }
        // Release a waiting reader even when this is a forced IDR. The
        // payload stays whole and the wakeup carries only the timestamp.
        if (s->moon_early && !early && *key) post_prefix(&now,NULL,0);
        return bytes>0 ? bytes+1 : -1;
    }
    if (w==3440) return -1;
    if (s->moon) {
        au_close(&s->au);
        if(s->trace_au>=0) close(s->trace_au);
        s->trace_au=-1;
        s->au.enabled=0;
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
