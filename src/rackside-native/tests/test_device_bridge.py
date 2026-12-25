"""Isolated profile selection. No shell, SSH process or KVM connection."""
from pathlib import Path
import json
import os
import sys
import tempfile
import unittest
from unittest.mock import patch

base = Path(__file__).resolve().parents[1]
admin = Path(os.environ.get('PRIZMA_ADMIN_SRC', base.parents[2] / 'Prizma-Web/admin'))
sys.path[:0] = [str(base), str(admin)]
import device_bridge as bridge


class DeviceProfiles(unittest.TestCase):
    host = '192.168.50.12'
    open = {'mode': 'open'}
    setup = {'mode': 'configure', 'identity': '/fixture/key', 'known_hosts': '/fixture/known_hosts'}

    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.old = self.root / 'Prizma Admin/device.json'
        self.old.parent.mkdir()
        self.dest = self.root / 'Prizma/Devices' / (self.host + '.json')
        self.old.write_text(json.dumps(dict(address=self.host, identity='old', known_hosts='trusted')))
        for name in ('SSH', 'Device'):
            stub = patch.object(bridge, name)
            setattr(self, name, stub.start())
            self.addCleanup(stub.stop)

    def test_explicit_host_only(self):
        for host in ['192.168.50.13','10.1.1.2','172.31.1.1']:
            self.assertIsNone(bridge.open_device(host,self.open,self.root))
        for host in ['::1','localhost','192.168.50.012','127.0.0.1','172.32.0.1','../../test','169.254.0.1']:
            with self.assertRaises(ValueError):
                bridge.open_device(host,self.open,self.root)
        self.SSH.assert_not_called()

    def test_uses_admin_in_place(self):
        bridge.open_device(self.host,self.open,self.root)
        self.SSH.assert_called_once_with(self.host,'old','trusted')
        self.assertFalse(self.dest.exists())
        self.Device.return_value.read.assert_not_called()

    def test_configure_checks_before_saving(self):
        before = self.old.read_bytes()
        bridge.open_device(self.host,self.setup,self.root)
        self.Device.return_value.read.assert_called_once_with()
        self.assertEqual(self.dest.stat().st_mode & 0o777,0o600)
        self.assertEqual(json.loads(self.dest.read_bytes()),
                         dict(address=self.host,identity='/fixture/key',known_hosts='/fixture/known_hosts'))
        saved = self.dest.read_bytes()
        self.Device.return_value.read.side_effect = bridge.DeviceError('Untrusted')
        with self.assertRaises(bridge.DeviceError):
            bridge.open_device(self.host,dict(self.setup, identity='/new'),self.root)
        self.assertEqual(self.dest.read_bytes(),saved)
        self.assertEqual(self.old.read_bytes(),before)
        self.SSH.reset_mock()
        bridge.open_device(self.host,self.open,self.root)
        self.SSH.assert_called_once_with(self.host,'/fixture/key','/fixture/known_hosts')

    def test_mismatched_saved_record_never_falls_back(self):
        self.dest.parent.mkdir(parents=True)
        self.dest.write_text('{"address":"10.0.0.6"}')
        self.assertIsNone(bridge.open_device(self.host,self.open,self.root))
        self.SSH.assert_not_called()

    def test_invalid_requests(self):
        for data in [dict(self.setup,identity='relative'),dict(self.setup,known_hosts='/file\n'),
                     dict(self.setup,other=True),dict(self.setup,known_hosts='/file"'),{},None]:
            with self.assertRaises(ValueError):
                bridge.open_device(self.host,data,self.root)
        self.SSH.assert_not_called()
        self.assertFalse(self.dest.exists())


if __name__ == '__main__':
    unittest.main()
