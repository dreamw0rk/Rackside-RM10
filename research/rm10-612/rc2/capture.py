#!/usr/bin/python3 -I
"""Keep web capture and ISP online capture mutually exclusive."""
import fcntl
import os
import sys

root = "/usr/libexec/rm10/hevc/"
# KVMD /info runs both queries while checking service health. Neither
# opens a camera. Never exempt a real invocation containing extra options.
if sys.argv[1:] in (["--version"], ["--features"]):
    os.execv(root + "ustreamer", sys.argv)
lock = os.open(root + "dvbm/picture", os.O_RDONLY)
fcntl.flock(lock, fcntl.LOCK_SH)
os.set_inheritable(lock, True)
os.execv(root + "ustreamer", sys.argv)
