"""Test-only RKNN launcher. Only the isolated worker sees the CMA heap alias."""
import ctypes
import os
import pwd
from pathlib import Path
import resource
import socket
import stat
import sys

ROOT=Path(__file__).resolve().parent
USER=pwd.getpwnam("kvmd")
LINK=ROOT/"chroma.sock"
lib=ctypes.CDLL(None,use_errno=True)

def mount(src,dst,kind,flags,opts=None):
    if lib.mount(src,os.fsencode(dst),kind,ctypes.c_ulong(flags),opts):
        raise OSError(ctypes.get_errno(),os.strerror(ctypes.get_errno()),dst)

def isolate():
    os.unshare(os.CLONE_NEWNS)
    mount(None,'/',None,0x4000|0x40000)
    dev=ROOT/'private'
    mount(b'tmpfs',dev,b'tmpfs',10,b'size=64k,mode=0700')
    for name,node,targets in (
        ('rga','/dev/rga',['/dev/rga']),
        ('npu','/dev/rknpu',['/dev/rknpu']),
        ('cma','/dev/rk_dma_heap/rk-dma-heap-cma',['/dev/dma_heap/system','/dev/dma_heap/system-uncached'])):
        st=os.stat(node)
        if not stat.S_ISCHR(st.st_mode): raise ValueError(node)
        dup=dev/name
        os.mknod(dup,stat.S_IFCHR|0o600,st.st_rdev)
        os.chown(dup,USER.pw_uid,-1)
        for target in targets:mount(os.fsencode(dup),target,None,4096)

def serve():
    os.umask(0o077)
    resource.setrlimit(resource.RLIMIT_CORE,(0,0))
    if len(sys.argv)!=2 or sys.argv[1] not in ('240','480','720','1440'):
        raise ValueError('invalid band height')
    if ROOT!=Path('/run/rm10-chroma14') or ROOT.stat().st_uid!=0 or ROOT.stat().st_mode&0o022:
        raise PermissionError(ROOT)
    isolate()
    server=socket.socket(socket.AF_UNIX,socket.SOCK_SEQPACKET)
    server.bind(str(LINK))
    os.chown(LINK,USER.pw_uid,-1)
    server.listen(1)
    os.setgroups([])
    os.setgid(USER.pw_gid)
    os.setuid(USER.pw_uid)
    os.dup2(server.fileno(),3,inheritable=True)
    os.set_inheritable(3,True)
    os.execve(ROOT/'chroma-npu',['chroma-npu',str(ROOT/('delta-'+sys.argv[1]+'.rknn'))],{})

if __name__=='__main__':serve()
