"""Board-side integration test. Use a private /dev and no access to real USB."""

import asyncio
import runpy

from kvmd.apps.kvmd.api.hid import HidApi
from kvmd.plugins.hid.otg.events import make_keyboard_event
from kvmd.plugins.hid.otg.keyboard import KeyboardProcess


class SimulatedHid:
    def __init__(self):
        # Construct only report state, never initialise or start a device process.
        self.kb = object.__new__(KeyboardProcess)
        self.kb._KeyboardProcess__pressed_mods = set()
        self.kb._KeyboardProcess__pressed_keys = [None] * 6
        self.reports = []

    def send_key_event(self, key, state, finish):
        assert not finish
        self.reports.extend(self.kb._process_event(make_keyboard_event(key, state)))


async def main():
    bridge = runpy.run_path("/run/rm10-moonlight/demand.py")
    sink = SimulatedHid()
    api = HidApi(sink, "")
    handler = api._HidApi__ws_bin_key_handler
    hid = bridge["Hid"]()

    async def emit(records):
        for record in records:
            assert record[0] == 1
            await handler(None, record[1:])

    for code in (42, 30, 30):
        await emit(hid.handle(5, code, 1, 0, 0))
    await emit(hid.release())
    assert sink.reports == [
        bytes.fromhex(x)
        for x in (
            "0200000000000000",
            "0200040000000000",
            "0200000000000000",
            "0000000000000000",
        )
    ]
    for code in sorted(bridge["KEYS"]):
        sink.reports.clear()
        for state in (1, 0):
            await emit(hid.handle(5, code, state, 0, 0))
        assert (
            len(sink.reports) == 2 and any(sink.reports[0]) and not any(sink.reports[1])
        )
    print("KVMD USB report tests passed", len(bridge["KEYS"]), "keyboard codes")


if __name__ == "__main__":
    asyncio.run(main())
