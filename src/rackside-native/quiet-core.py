"""Remove the upstream display-wake gesture in a private build tree."""
import pathlib
import runpy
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
# before the AES-GCM check. Queue handling below is a Mac-only opt-in.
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
if sys.argv[2:] == ['--mac-ingress']:
    runpy.run_path(str(pathlib.Path(__file__).with_name("mouse-core.py")))["prepare"](d)
    (d / 'VideoIngress.h').write_bytes(pathlib.Path(__file__).with_name('VideoIngress.h').read_bytes())
    # Preserve the original consumer, flush, restart and error paths. Only
    # the compressed-video queue can opt into a tightly bounded extension.
    (d/'DecodeQueue.h').write_bytes(pathlib.Path(__file__).with_name('DecodeQueue.h').read_bytes())
    dep=d/'VideoDepacketizer.c'
    code=dep.read_text()
    for marker, replacement in [
        ('#include "Limelight-internal.h"', '#include "Limelight-internal.h"\n#define RN_DECODE_QUEUE_IMPL\n#include "DecodeQueue.h"'),
        ('LbqInitializeLinkedBlockingQueue(&decodeUnitQueue, 15);', 'LbqInitializeLinkedBlockingQueue(&decodeUnitQueue, rnDecodeLimit());'),
        ('LbqOfferQueueItem(&decodeUnitQueue, qdu, &qdu->entry)', 'rnOfferDecodeUnit(&decodeUnitQueue, qdu)'),
    ]:
        if code.count(marker)!=1:
            raise SystemExit('Unexpected Moonlight depacketizer')
        code=code.replace(marker,replacement)
    dep.write_text(code)
    slots['#include "Limelight-internal.h"'] += '\n#define RN_INGRESS_IMPL\n#include "VideoIngress.h"'
    slots['static void VideoReceiveThreadProc(void* context) {'] = '''static void VideoReceiveThreadProc(void* context) {
    rnStartIngress(rtpSocket);
    RNIngress ingress = {0};'''
    slots['''        err = recvUdpSocket(rtpSocket,
                            encrypted ? encryptedBuffer : buffer,
                            receiveSize,
                            useSelect,
                            NULL,
                            NULL);'''] = '''        err = rnReadPacket(rtpSocket, encrypted ? encryptedBuffer : buffer,
                           receiveSize, useSelect, &ingress);'''
    key = '        packet->ssrc = BE32(packet->ssrc);'
    slots[key] = slots[key].replace('            rnReceiveRTP(', '''            if (rnIngressObserver && (!rnSeen || (int32_t)(frame-rnNewest)>0))
                rnIngressObserver(frame, ingress.readUS, ingress.queuedUS);
            rnReceiveRTP(''')
elif sys.argv[2:]:
    raise SystemExit("unknown overlay option")
for marker, replacement in slots.items():
    if data.count(marker) != 1:
        raise SystemExit("Unexpected Moonlight video path")
    data = data.replace(marker, replacement)
(d / 'RTPHealth.h').write_bytes(pathlib.Path(__file__).with_name('RTPHealth.h').read_bytes())
v.write_text(data)
