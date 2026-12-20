#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail
cd "$(dirname "$0")"
build=$(mktemp -d)
trap 'rm -rf "$build"' EXIT
plutil -lint Info.plist PrivacyInfo.xcprivacy
xcrun --sdk macosx clang -fobjc-arc -I. -I../rackside-native -Wall -Werror \
    Tests/Portable.m MobileProfile.m Connections.m -framework CoreGraphics -framework Foundation -framework Security -o "$build/test"
"$build/test"
if [ -d /opt/homebrew/opt/opus/include ] && [ -d /opt/homebrew/opt/opus/lib ]; then
    xcrun --sdk macosx clang -I../rackside-native -I/opt/homebrew/opt/opus/include \
        -L/opt/homebrew/opt/opus/lib -Wall -Werror -x c - -lopus -framework AudioToolbox -o "$build/audio" <<'EOF'
#include <AudioToolbox/AudioToolbox.h>
#include <opus/opus.h>
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef struct { const void *ptr; UInt32 len; AudioStreamPacketDescription desc; int used; } Ctx;
enum { kEnd = 0x524E4550 };
static OSStatus provide(AudioConverterRef conv, UInt32 *ioPackets, AudioBufferList *ioData,
                        AudioStreamPacketDescription **outDesc, void *inUserData) {
    (void)conv;
    Ctx *c = (Ctx *)inUserData;
    if (c->used) { *ioPackets = 0; return kEnd; }
    c->used = 1;
    ioData->mNumberBuffers = 1;
    ioData->mBuffers[0].mNumberChannels = 2;
    ioData->mBuffers[0].mDataByteSize = c->len;
    ioData->mBuffers[0].mData = (void *)c->ptr;
    c->desc.mStartOffset = 0;
    c->desc.mVariableFramesInPacket = 0;
    c->desc.mDataByteSize = c->len;
    if (outDesc) *outDesc = &c->desc;
    *ioPackets = 1;
    return noErr;
}
int main(void) {
    int err = 0;
    OpusEncoder *enc = opus_encoder_create(48000, 2, OPUS_APPLICATION_AUDIO, &err);
    assert(enc && err == 0);
    AudioStreamBasicDescription in = { .mSampleRate = 48000, .mFormatID = kAudioFormatOpus, .mChannelsPerFrame = 2, .mFramesPerPacket = 0 };
    AudioStreamBasicDescription out = { .mSampleRate = 48000, .mFormatID = kAudioFormatLinearPCM,
        .mFormatFlags = kAudioFormatFlagIsSignedInteger | kAudioFormatFlagIsPacked,
        .mBitsPerChannel = 16, .mChannelsPerFrame = 2, .mFramesPerPacket = 1, .mBytesPerFrame = 4, .mBytesPerPacket = 4 };
    AudioConverterRef conv = NULL;
    assert(AudioConverterNew(&in, &out, &conv) == noErr && conv);
    opus_int16 pcm[480 * 2];
    int peak = 0;
    for (int f = 0; f < 6; f++) {
        for (int i = 0; i < 480; i++) {
            opus_int16 v = (opus_int16)(sin(2.0 * 3.141592653589793 * 440.0 * (f * 480 + i) / 48000.0) * 16000.0);
            pcm[i * 2] = v;
            pcm[i * 2 + 1] = -v;
        }
        unsigned char pkt[400];
        int n = opus_encode(enc, pcm, 480, pkt, sizeof(pkt));
        assert(n > 0);
        int16_t decoded[960 * 2] = {0};
        AudioBufferList abl = { .mNumberBuffers = 1, .mBuffers = {{ .mNumberChannels = 2, .mDataByteSize = sizeof(decoded), .mData = decoded }} };
        UInt32 outFrames = 960;
        Ctx c = { .ptr = pkt, .len = (UInt32)n, .used = 0 };
        OSStatus st = AudioConverterFillComplexBuffer(conv, provide, &c, &outFrames, &abl, NULL);
        assert((st == noErr || st == kEnd) && outFrames > 0);
        for (UInt32 i = 0; i < outFrames * 2; i++) if (abs(decoded[i]) > peak) peak = abs(decoded[i]);
    }
    assert(peak > 1000);
    AudioConverterDispose(conv);
    opus_encoder_destroy(enc);
    puts("AudioToolbox kAudioFormatOpus decode OK");
    return 0;
}
EOF
    "$build/audio"
fi
