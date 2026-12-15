"""Lab-only replacement for the RAM server's source.py. No HDMI lease or disk IO."""

import os
import signal
import stat

if (
    os.getuid() == 0
    or os.uname().release != "6.12.69-rm10-slice1"
    or os.getenv("RM10_SOURCE") != "hdmi"
    or os.getenv("RM10_KBPS") != "60000"
    or os.getenv("RM10_FIXTURE_MODE") != "2"
):
    raise SystemExit("Requires the Mac 2304x1440 60 Mbps test session")

signal.signal(signal.SIGPIPE, signal.SIG_DFL)
signal.alarm(60)
fd = os.open("/run/rm10-line/au", os.O_RDONLY | os.O_NOFOLLOW)
if not stat.S_ISFIFO(os.fstat(fd).st_mode):
    raise SystemExit("Expected a capture pipe")
while os.splice(fd, 1, 262144):
    pass
