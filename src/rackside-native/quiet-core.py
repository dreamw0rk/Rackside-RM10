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

# Instrument only authenticated/decrypted video. Do not move the callback
# before the AES-GCM check or change the pinned library's queue semantics.
d = p.parent
v = d / 'VideoStream.c'
data = v.read_text()
slots = {
    '#include "Limelight-internal.h"': '#include "Limelight-internal.h"\n#define RN_RTP_IMPL\n#include "RTPHealth.h"',
    '    RtpvInitializeQueue(&rtpQueue);': '    rnResetTraffic();\n    RtpvInitializeQueue(&rtpQueue);',
    '        packet->ssrc = BE32(packet->ssrc);': '''        packet->ssrc = BE32(packet->ssrc);
        int rnOffset = (int)sizeof(*packet) + ((packet->header & FLAG_EXTENSION) ? 4 : 0);
        if (err >= rnOffset + (int)sizeof(NV_VIDEO_PACKET)) {
            uint32_t frame = LE32(((PNV_VIDEO_PACKET)(buffer + rnOffset))->frameIndex);
            rnReceiveRTP(frame, (unsigned)err);
        }''',
}
for marker, replacement in slots.items():
    if data.count(marker) != 1:
        raise SystemExit("Unexpected Moonlight video path")
    data = data.replace(marker, replacement)
(d / 'RTPHealth.h').write_bytes(pathlib.Path(__file__).with_name('RTPHealth.h').read_bytes())
v.write_text(data)
