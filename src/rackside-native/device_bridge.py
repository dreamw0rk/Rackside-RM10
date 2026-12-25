# SPDX-License-Identifier: AGPL-3.0-or-later
"""One native window, one host. Paths arrive over stdin, never via WebKit."""
import ipaddress
import json
import os
from pathlib import Path
import sys
import tempfile

from device import Device, SSH, DeviceError
from server import Panel, serve

SUPPORT = Path.home() / 'Library/Application Support'
NETWORKS = tuple(map(ipaddress.IPv4Network, ('10.0.0.0/8','172.16.0.0/12','192.168.0.0/16')))


def open_device(host, request, root=SUPPORT):
    addr = ipaddress.IPv4Address(host)
    if str(addr) != host or not any(addr in network for network in NETWORKS):
        raise ValueError('host')
    dest = root / 'Prizma/Devices' / (host + '.json')
    if request == {'mode': 'open'}:
        path = dest if dest.exists() else root / 'Prizma Admin/device.json'
        if not path.is_file():
            return None
        data = json.loads(path.read_text())
        if not isinstance(data, dict) or data.get('address') != host:
            return None
        return Device(SSH(host, data['identity'], data['known_hosts']), host)
    if (not isinstance(request, dict) or request.get('mode') != 'configure'
            or set(request) != {'mode', 'identity', 'known_hosts'}):
        raise ValueError('request')
    data = {'address': host}
    for key in ('identity', 'known_hosts'):
        path = request[key]
        if not isinstance(path, str) or not Path(path).is_absolute() or any(c in path for c in '"\r\n%'):
            raise ValueError('path')
        data[key] = path
    device = Device(SSH(host, data['identity'], data['known_hosts']), host)
    device.read()  # Verify pinned SSH and a compatible snapshot before saving.
    dest.parent.mkdir(parents=True, exist_ok=True, mode=0o700)
    with tempfile.NamedTemporaryFile('w', dir=dest.parent, delete=False) as f:
        try:
            json.dump(data, f)
            f.close()
            os.replace(f.name, dest)
        finally:
            Path(f.name).unlink(missing_ok=True)
    return device


def main():
    try:
        device = open_device(sys.argv[1], json.loads(sys.stdin.readline(32768)))
        if device is None:
            print('NEED_PROFILE', flush=True)
            return
        panel = Panel(device)
    except DeviceError:
        print('SSH_FAILED', flush=True)
        return
    except (ValueError, KeyError, TypeError, OSError, IndexError):
        print('INVALID_PROFILE', flush=True)
        return
    serve(panel, bridge=True)


if __name__ == '__main__':
    main()
