"""Remove the upstream display-wake gesture in a private build tree."""
import pathlib
import sys
p = pathlib.Path(sys.argv[1]) / "src" / "Connection.c"
before = """    // Wiggle the mouse a bit to wake the display up
    LiSendMouseMoveEvent(1, 1);
    PltSleepMs(10);
    LiSendMouseMoveEvent(-1, -1);
    PltSleepMs(10);"""
original = p.read_text()
if original.count(before) != 1 or original.count("LiSendMouseMoveEvent(") != 2:
    raise SystemExit("Unexpected input startup sequence in pinned Moonlight")
p.write_text(original.replace(before, "    // Prizma: only forward deliberate user input."))
