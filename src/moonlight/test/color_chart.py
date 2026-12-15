"""Offline sRGB patch target and an opt-in NV12 range/matrix check for the Mac client."""
import math

# Full screen, six columns. Deliberately non-monotonic first row for detection.
PATCHES = [(v, v, v) for v in (0, 255, 32, 224, 96, 160, 8, 16, 64, 128, 235, 247)]
PATCHES += [(255, 0, 0), (0, 255, 0), (0, 0, 255), (0, 255, 255), (255, 0, 255), (255, 255, 0),
            (200, 50, 50), (50, 200, 50), (50, 50, 200), (50, 200, 200), (200, 50, 200), (200, 200, 50)]


def expected(standard, full):
    kr, kb = {"BT.601": (0.299, 0.114), "BT.709": (0.2126, 0.0722)}[standard]
    out = []
    for r, g, b in PATCHES:
        y = r * kr + g * (1 - kr - kb) + b * kb
        c = 1 if full else 224 / 255
        out.extend((y if full else 16 + y * 219 / 255,
                    128 + (b - y) * c / (2 - 2 * kb),
                    128 + (r - y) * c / (2 - 2 * kr)))
    return bytes(max(0, min(255, round(v))) for v in out)


def identify(samples):
    if len(samples) != 72:
        raise ValueError("Expected 24 YCbCr patch means")
    candidates = []
    for matrix in ("BT.601", "BT.709"):
        for full in (False, True):
            diff = [abs(x-y) for x, y in zip(samples, expected(matrix, full))]
            rms = math.sqrt(sum(d*d for d in diff) / len(diff))
            candidates.append((rms, matrix, full, max(diff)))
    candidates.sort()
    rms, matrix, full, peak = candidates[0]
    # Fail closed for gradients, unrecognised desktops, clipping or a VDI
    # transform inconsistent with the four candidate conversions.
    if rms > 4 or peak > 12 or candidates[1][0] < rms + 3:
        raise ValueError("Ambiguous chart or extra color conversion. Keep existing settings.")
    return dict(matrix=matrix, range="full" if full else "limited", black=samples[0],
                white=samples[3], rms=round(rms, 2), peak=peak)


def html(*, plain=False):
    cells = "".join('<div style="background:rgb(%d,%d,%d)"></div>' % rgb for rgb in PATCHES)
    page = """<!doctype html><html lang="ru"><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<link rel="icon" href="data:,"><title>RM10 · Проверка цвета SDR</title>
<style>
html,body{margin:0;width:100%;height:100%;background:#111;color:#fff;font:16px system-ui}
main{width:100%;height:100%;display:grid;grid-template-columns:repeat(6,1fr);grid-template-rows:repeat(4,1fr)}
</style>
<main>""" + cells + """</main>"""
    if plain:
        return page + "</html>"
    return page + """
<style>
aside{position:fixed;inset:0;display:grid;place-items:center;background:#10121c99}
section{max-width:31em;margin:20px;padding:28px;border-radius:18px;background:#20232d;line-height:1.5}
h1{font-size:1.4em;margin:0}p{color:#e2e4ed}
button{font:inherit;cursor:pointer;border:0;border-radius:8px;background:#b6e4fb;color:#121b28;padding:.6em 1em}
[hidden]{display:none}
</style>
<aside><section><h1>RM10 · Проверка цвета SDR</h1>
<p>Откройте таблицу на компьютере, который подаёт HDMI. Отключите ночной режим и HDR.
Для проверки только RM10 откройте её вне VDI. Внутри VDI замер включает обработку удалённого рабочего стола.</p>
<p>После нажатия на кнопку должны быть видны только 24 цветовых поля. Если браузер не развернулся, нажмите F11.
Уберите курсор к краю. Для выхода нажмите Esc.</p>
<button>Показать на весь экран</button></section></aside>
<script>
const panel = document.querySelector("aside");
document.querySelector("button").onclick = async () => {
 panel.hidden = true;
 try { await document.documentElement.requestFullscreen(); } catch {}
};
document.onfullscreenchange = () => {panel.hidden = !!document.fullscreenElement;};
document.onkeydown = e => {if (e.key === "Escape") panel.hidden = false;};
</script></html>"""


if __name__ == "__main__":
    import argparse
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--plain", action="store_true", help="Show all 24 fields without JavaScript or a button")
    print(html(plain=parser.parse_args().plain))
