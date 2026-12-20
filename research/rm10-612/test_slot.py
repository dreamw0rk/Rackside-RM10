"""Offline tests for the two firmware entry points. No device access."""

import importlib.util
import os
from pathlib import Path
import sys
import unittest
from types import SimpleNamespace
from unittest.mock import Mock, patch

import line_lab
import picture_lab

spec = importlib.util.spec_from_file_location("slot_ml", Path(__file__).with_name("slot-ml.py"))
slot = importlib.util.module_from_spec(spec)
spec.loader.exec_module(slot)


class TrialTests(unittest.TestCase):
    def test_only_extended_fit_gets_extra_time(self):
        for token, bound in [("", 1200), ("rm10.soak=84000", 1200),
                             ("xrm10.soak=8400", 1200), ("rm10.soak=8400", 8400)]:
            with self.subTest(token=token), patch.dict(os.environ, RM10_LAB_SOAK="1"), \
                    patch.object(Path, "read_text", return_value="rm10.trial=612 " + token):
                self.assertEqual(line_lab.guard_seconds(), bound)

    def test_count_limits_before_hardware(self):
        with patch.object(picture_lab.os, "geteuid", return_value=1):
            for mode, count, oracle in [(23, 432181, False), (23, 2001, True),
                                        (14, 2001, False), (23, 59, False)]:
                with self.assertRaisesRegex(RuntimeError, "Test configuration"):
                    picture_lab.run(mode, count, oracle=oracle)
            with self.assertRaisesRegex(RuntimeError, "Need root"):
                picture_lab.run(23, 432180)


class ControllerTests(unittest.TestCase):
    lan = "192.168.1.2 32100 192.168.1.3 22"

    def setUp(self):
        self.stub = Mock()
        for ctx in (patch.dict(sys.modules, deploy=self.stub),
                    patch.object(sys, "path", sys.path.copy()),
                    patch.object(sys, "argv", ["moonlight"]),
                    patch.dict(os.environ, SSH_CONNECTION=self.lan),
                    patch.object(os, "geteuid", return_value=0),
                    patch.object(os, "uname", return_value=SimpleNamespace(release="6.12.69-rm10-slice1"))):
            ctx.start()
            self.addCleanup(ctx.stop)

    def test_start(self):
        slot.main(["start"])
        self.stub.remote.assert_called_once_with(installed=slot.HERE, local_pin=None)
        self.assertEqual(sys.argv[1:], ["live", "direct", "segments"])

    def test_reject_untrusted_context(self):
        for connection in ("", self.lan.replace("192.168.1.2", "127.0.0.1"),
                           self.lan.replace("192.168.1.3", "8.8.8.8")):
            with patch.dict(os.environ, SSH_CONNECTION=connection), self.assertRaises(SystemExit):
                slot.main(["start"])
        with patch.object(os, "geteuid", return_value=1), self.assertRaises(SystemExit):
            slot.main(["start"])
        with self.assertRaises(SystemExit):
            slot.main(["bench"])
        self.stub.remote.assert_not_called()

    def test_pin_is_not_a_command_argument(self):
        with patch.object(slot.getpass, "getpass", return_value="12x4"), self.assertRaises(SystemExit):
            slot.main(["pin"])
        self.stub.remote.assert_not_called()
        with patch.object(slot.getpass, "getpass", return_value="0123"):
            slot.main(["pin"])
        self.stub.remote.assert_called_once_with(installed=slot.HERE, local_pin=b"0123")
        self.assertNotIn("0123", sys.argv)


class PacingTests(unittest.TestCase):
    def _load_control(self):
        c_spec = importlib.util.spec_from_file_location(
            "rc2_control", Path(__file__).with_name("rc2") / "control.py"
        )
        mod = importlib.util.module_from_spec(c_spec)
        c_spec.loader.exec_module(mod)
        return mod

    def test_bind_interface_prefers_configured_ip(self):
        ctrl = self._load_control()
        with patch.object(Path, "read_text", return_value="RM10_BIND=192.168.1.10\nRM10_PEER=192.168.1.2\n"), \
                patch.object(ctrl.sp, "check_output", return_value="2: eth0    inet 192.168.1.10/24 brd 192.168.1.255 scope global eth0\n"):
            self.assertEqual(ctrl.bind_interface(), "eth0")

    def test_bridge_socket_owner_matches_trusted_hid_service(self):
        ctrl = self._load_control()
        users = {"kvmd": SimpleNamespace(pw_uid=105, pw_gid=113),
                 "kvmd-localhid": SimpleNamespace(pw_uid=109, pw_gid=119)}
        with patch.object(ctrl.pwd, "getpwnam", side_effect=users.__getitem__), \
                patch.object(ctrl, "directory") as directory:
            ctrl.setup()
        directory.assert_any_call(ctrl.RUN / "mouse", 109, 113, 0o710)
        directory.assert_any_call(ctrl.RUN / "state", 105, 113, 0o710)
        unit = (Path(ctrl.__file__).parent / "rm10-ml-demand.service").read_text()
        self.assertIn("User=kvmd-localhid\nGroup=kvmd\n", unit)
        self.assertIn("PrivateDevices=yes", unit)

    def test_bind_interface_falls_back_to_default_route(self):
        ctrl = self._load_control()
        route = (
            "Iface\tDestination\tGateway\tFlags\tRefCnt\tUse\tMetric\n"
            "wlan0\t00000000\t0101A8C0\t0003\t0\t0\t600\n"
            "end0\t00000000\t0101A8C0\t0003\t0\t0\t100\n"
        )
        with patch.object(Path, "read_text", side_effect=[FileNotFoundError(), route]):
            self.assertEqual(ctrl.bind_interface(), "end0")

    def test_setup_pacing_is_best_effort(self):
        ctrl = self._load_control()
        with patch.object(ctrl.sp, "run", return_value=SimpleNamespace(returncode=0)) as run:
            self.assertTrue(ctrl.setup_pacing("eth0"))
            run.assert_called_once_with(
                ["tc", "qdisc", "replace", "dev", "eth0", "root", "fq"],
                timeout=2, stdout=ctrl.sp.DEVNULL, stderr=ctrl.sp.DEVNULL,
            )
        with patch.object(ctrl.sp, "run", side_effect=FileNotFoundError()):
            self.assertFalse(ctrl.setup_pacing("eth0"))
        with patch.object(ctrl.sp, "run", return_value=SimpleNamespace(returncode=2)):
            self.assertFalse(ctrl.setup_pacing("eth0"))
        self.assertFalse(ctrl.setup_pacing("eth0;rm"))


class SlotPackagingTests(unittest.TestCase):
    def _load_slot_image(self):
        img_spec = importlib.util.spec_from_file_location(
            "slot_image", Path(__file__).with_name("slot-image.py")
        )
        mod = importlib.util.module_from_spec(img_spec)
        img_spec.loader.exec_module(mod)
        return mod

    def test_static_adaptive_worker(self):
        mod = self._load_slot_image()
        cpu = b"NV16 CPU accepted= NV16 CPU worker unavailable"
        mod.check_cpu422(cpu + b" libx265.so\0")
        for old in (b"NV16 applied=", cpu + b" libx265.so.199", cpu + b" libnuma.so.1"):
            with self.assertRaises(ValueError):
                mod.check_cpu422(old)

    def test_module_abi_requires_preempt_even_for_same_release(self):
        mod = self._load_slot_image()
        current = b"vermagic=" + mod.REL.encode() + b" SMP preempt mod_unload aarch64\0"
        mod.check_module_abi(current)
        for wrong in (current.replace(b"preempt ", b""), current.replace(b"preempt", b"preempt_rt"),
                      current.replace(b"aarch64", b"x86_64"), current[:-1]):
            with self.assertRaises(ValueError):
                mod.check_module_abi(wrong)

    def test_plan_control_assets_and_moonlight_unit(self):
        here = Path(__file__).resolve().parent
        mod = self._load_slot_image()
        screen_unit = here.parents[1] / "os/package/rm10-screen/rm10-screen.service"
        files, links = mod.plan_control_assets(here / "rc2", screen_unit)
        self.assertIn("usr/libexec/rm10/hevc/ctl.py", files)
        self.assertEqual(files["usr/libexec/rm10/hevc/ctl.py"][0], "755")
        self.assertIn("usr/lib/systemd/system/rm10-hevc-ctl.socket", files)
        self.assertIn("usr/lib/systemd/system/rm10-hevc-ctl.service", files)
        self.assertIn("usr/lib/systemd/system/rm10-screen.service", files)
        self.assertIn(b"dev-fb0.device", files["usr/lib/systemd/system/rm10-screen.service"][1])
        self.assertIn(b'KERNEL=="fb0", TAG+="systemd"',
                      files["usr/lib/udev/rules.d/61-rm10-screen.rules"][1])
        self.assertEqual(
            links["usr/lib/systemd/system/sockets.target.wants/rm10-hevc-ctl.socket"],
            "../rm10-hevc-ctl.socket",
        )
        ml_unit = (here / "rc2/rm10-moonlight.service").read_text()
        self.assertIn("SupplementaryGroups=audio", ml_unit)
        self.assertIn("EnvironmentFile=-/userdata/system/rm10-hevc/lan", ml_unit)
        self.assertIn("ExecStopPost=-/usr/bin/rm -f /run/rm10-moonlight/state/screen.json", ml_unit)
        setup = (here / "rc2/rm10-hevc-setup.service").read_text()
        self.assertIn("After=kvmd-state.service network-online.target", setup)

    def test_rgb_service_bound_to_staged_kernel_and_module(self):
        mod = self._load_slot_image()
        src = (Path(__file__).parent / "rc2/rgb-service.py").read_bytes()
        notes, module = bytes(range(84)), b"test module"
        service = mod.bind_rgb_service(src, notes, b"image" + notes, module)
        compile(service, "service.py", "exec")
        for blob in (notes, module):
            self.assertIn(mod.base.digest(blob).encode(), service)
        for kernel in (b"unrelated", notes * 2):
            with self.assertRaises(ValueError):
                mod.bind_rgb_service(src, notes, kernel, module)
        with self.assertRaises(ValueError):
            mod.bind_rgb_service(src.replace(b"NOTES =", b"OTHER ="), notes, notes, module)

    def test_validate_screen_elf_markers(self):
        mod = self._load_slot_image()
        header = b"\x7fELF\x02\x01" + b"\x00" * 12 + b"\xb7\x00" + b"\x00" * 16
        good = header + b"ml-pin screen.json"
        self.assertEqual(mod.validate_screen_elf(good), good)
        with self.assertRaises(ValueError):
            mod.validate_screen_elf(header + b"old-screen")
        with self.assertRaises(ValueError):
            mod.validate_screen_elf(b"not-an-elf ml-pin screen.json")
