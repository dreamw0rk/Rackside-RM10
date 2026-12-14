"""Reproducible replay: use only one packed reference from an earlier RM10 capture."""
W, H, FPS, N = 1920, 1080, 30, 60
SIZE = W*H*3//2
STAGES = ("still", "pointer", "scroll", "drag", "settled")


def pointer(buf, step, pitch=W, lines=H):
    x = 282 + step*20
    y = 340 + (step*6 if step < 30 else (60-step)*6)
    for r in range(22):
        i = (y+r)*pitch+x
        n = r//2 + 2
        buf[i:i+n] = bytes([16]) + bytes([234])*(n-2) + bytes([16])
        q = pitch*lines + ((y+r)//2)*pitch + x
        buf[q:q+((n+1)&~1)] = bytes([128])*((n+1)&~1)


def rect(out, source, x, y, sx, sy, width, height, shift=0, pitch=W, lines=H):
    # Operate on both planes, with wrap around inside the source rectangle.
    for offset, div in [(0, 1), (pitch*lines, 2)]:
        top = offset + (sy//div)*pitch + sx
        start = offset + (y//div)*pitch + x
        for line in range(height//div):
            a = start + line*pitch
            b = top + (line+shift//div)%(height//div)*pitch
            out[a:a+width] = source[b:b+width]


def frames(base, limit=None, odd=False):
    if len(base) != SIZE:
        raise ValueError("Use one packed 1920x1080 NV12 frame")
    if odd:
        # A separate cold start followed by a 9-pixel vertical step.
        # Chroma moves in whole UV rows, rounding down on odd luma steps.
        for i in range(min(limit or N, N)):
            out = bytearray(base)
            rect(out, base, 144, 146, 144, 146, 1624, 784, i*9)
            yield i, bytes(out)
        return
    last = base
    for i in range(min(limit or N*len(STAGES), N*len(STAGES))):
        phase, t = divmod(i, N)
        if phase == 1:
            out = bytearray(base)
            pointer(out, t)
            last = bytes(out)
        elif phase == 2:
            out = bytearray(base)
            rect(out, base, 144, 146, 144, 146, 1624, 784, (t+1)*10)
            last = bytes(out)
        elif phase == 3:
            out = bytearray(base)
            rect(out, base, 108+t*14, 96+t*6, 320, 236, 824, 530)
            last = bytes(out)
        yield i, last


def tile_qhd(frame):
    # Repeat Y and UV independently. No signal changes on the attached PC.
    parts = []
    for offset, height, target in [(0, H, 1440), (W*H, H//2, 720)]:
        for y in range(target):
            i = offset + y % height * W
            parts.append(frame[i:i+W] + frame[i:i+2560-W])
    return b"".join(parts)
