#!/usr/bin/python3 -I
"""Opt-in Moonlight control on a local Rackside slot, invoked over IPv4 SSH."""
import getpass
import ipaddress
import os
from pathlib import Path
import sys

HERE = Path(__file__).resolve().parent


def main(args):
    if len(args) != 1 or args[0] not in ("start", "stop", "status", "pin"):
        raise SystemExit("Usage: moonlight {start|status|pin|stop}")
    if os.geteuid() or os.uname().release != "6.12.69-rm10-slice1":
        raise SystemExit("Requires the installed RM10 6.12 system")
    addr = os.environ.get("SSH_CONNECTION", "").split()
    if len(addr) != 4:
        raise SystemExit("Use a direct IPv4 SSH session from the Moonlight client")
    for host in addr[::2]:
        ip = ipaddress.IPv4Address(host)
        if ip.is_unspecified or ip.is_loopback or ip.is_multicast or not ip.is_private:
            raise SystemExit("Use a private LAN address")
    sys.path.insert(0, str(HERE))
    from deploy import remote

    cmd = args[0]
    pin = None
    if cmd == "pin":
        pin = getpass.getpass("Moonlight PIN: ").strip().encode()
        if len(pin) != 4 or not pin.isdigit():
            raise SystemExit("Expected four digits")
    sys.argv = [sys.argv[0], "live" if cmd == "start" else cmd, "direct", "segments"]
    remote(installed=HERE, local_pin=pin)


if __name__ == "__main__":
    main(sys.argv[1:])
