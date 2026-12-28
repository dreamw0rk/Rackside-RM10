"""Mac-only edits to the pinned absolute mouse producer and its worker."""

import sys
from pathlib import Path


def prepare(directory):
    src = Path(directory)
    header = Path(__file__).with_name("MouseDelivery.h")
    target = src / "InputStream.c"
    data = target.read_text()
    edits = [
        (
            '#include "Limelight-internal.h"',
            '#include "Limelight-internal.h"\n#define RN_MOUSE_DELIVERY_IMPL\n#include "MouseDelivery.h"',
        ),
        (
            "    int relMouseDeltaX;",
            "    unsigned rnMouseMode;\n    uint64_t rnMouseWhen;\n    int relMouseDeltaX;",
        ),
        (
            "    uint64_t lastMousePacketTime = 0;",
            """    uint64_t lastMousePacketTime = 0, rnNextMouse = 0;
    mach_timebase_info_data_t rnScale = {0};
    mach_timebase_info(&rnScale);""",
        ),
        (
            "    holder->packet.mouseMoveAbs.x = BE16(x);",
            """    holder->rnMouseMode = atomic_load_explicit(&rnDeliveryMode, memory_order_acquire);
    holder->rnMouseWhen = (holder->rnMouseMode & RNMouseObserve) ? PltGetMicroseconds() : 0;
    holder->packet.mouseMoveAbs.x = BE16(x);""",
        ),
    ]
    for marker, value in edits:
        if data.count(marker) != 1:
            raise SystemExit("Unexpected pinned mouse input layout")
        data = data.replace(marker, value)
    # Never change relative motion, pen, gamepad, key or button handling.
    start = data.index("else if (holder->packet.header.magic == LE32(MOUSE_MOVE_ABS_MAGIC)) {")
    stop = data.index("        // If it's a pen packet", start)
    part = data[start:stop]
    before = """            uint64_t now = PltGetMillis();

            // Delay for batching if required
            if (now < lastMousePacketTime + MOUSE_BATCHING_INTERVAL_MS) {
                flushInputOnControlStream();
                PltSleepMs((uint32_t)(lastMousePacketTime + MOUSE_BATCHING_INTERVAL_MS - now));
                now = PltGetMillis();
            }"""
    after = """            unsigned mode = atomic_load_explicit(&rnDeliveryMode, memory_order_acquire);
            uint64_t now = PltGetMillis();
            bool deferred = false;
            if ((mode & RNMouseFast) && rnScale.numer && rnScale.denom) {
                uint64_t us = PltGetMicroseconds();
                if (RNMouseWaitUS(rnNextMouse, us)) {
                    flushInputOnControlStream();
                    unsigned delay = RNMouseWaitUS(rnNextMouse, PltGetMicroseconds());
                    deferred = delay != 0;
                    rnWaitForMouse(delay, rnScale);
                    us = PltGetMicroseconds();
                }
                rnNextMouse = RNMouseAdvanceUS(rnNextMouse, us);
                now = us / 1000;
            } else {
                rnNextMouse = 0;
                if (now < lastMousePacketTime + MOUSE_BATCHING_INTERVAL_MS) {
                    flushInputOnControlStream();
                    deferred = true;
                    PltSleepMs((uint32_t)(lastMousePacketTime + MOUSE_BATCHING_INTERVAL_MS - now));
                    now = PltGetMillis();
                }
            }"""
    last = "            lastMousePacketTime = now;"
    if part.count(before) != 1 or part.count(last) != 1:
        raise SystemExit("Unexpected pinned absolute mouse worker")
    part = part.replace(before, after).replace(
        last,
        """            lastMousePacketTime = now;
            if (holder->rnMouseMode == mode && (mode & RNMouseObserve)) {
                rnMouseSent(mode, holder->rnMouseWhen, PltGetMicroseconds(), deferred);
            }""",
    )
    target.write_text(data[:start] + part + data[stop:])
    (src / header.name).write_bytes(header.read_bytes())


if __name__ == "__main__":
    if len(sys.argv) != 2:
        raise SystemExit("Expected the private Moonlight src directory")
    prepare(sys.argv[1])
