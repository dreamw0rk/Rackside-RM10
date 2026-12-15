"""Test-only RKNN launcher. Only the isolated worker sees the CMA heap alias."""
import array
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
LINK=ROOT/"roi.sock"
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
    isolate()
    server=socket.socket(socket.AF_UNIX,socket.SOCK_SEQPACKET)
    server.bind(str(LINK))
    os.chown(LINK,USER.pw_uid,-1)
    server.listen(2)
    os.setgroups([])
    os.setgid(USER.pw_gid)
    os.setuid(USER.pw_uid)
    while True:
        client,_=server.accept()
        with client:
            client.settimeout(1)
            try: tag,files,flags,_=socket.recv_fds(client,1,2)
            except (OSError,ValueError):continue
        try:
            if tag!=b'R' or flags or len(files)!=2:continue
            src,mem=files
            if not stat.S_ISSOCK(os.fstat(src).st_mode):continue
            # Unlike memfd, an exported Linux DMA-BUF has no S_IFREG bits.
            info=os.fstat(mem)
            link=os.readlink(f"/proc/self/fd/{mem}")
            if not ((stat.S_ISREG(info.st_mode) and info.st_size==1152*720 and
                     link.startswith('/memfd:rm10-luma')) or
                    (link=='/dmabuf:' and info.st_size==831488)):continue
            pid=os.fork()
            if not pid:
                try:
                    os.dup2(src,3)
                    os.dup2(mem,4)
                    os.execve(ROOT/'roi-worker',['roi-worker',str(ROOT/'text.rknn')],{})
                finally:os._exit(3)
        finally:
            for fd in files:os.close(fd)
        status=os.waitpid(pid,0)[1]
        print("worker exit",status,flush=True)

if __name__=="__main__":serve()
