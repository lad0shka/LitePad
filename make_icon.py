"""Writes the icon of LitePad, textapp/litepad.ico: a sheet and a pen, in the look of the ELFiles folder (res/elfiles.svg).

From 32 px on it is litepad.svg. Smaller ones are drawn here for their own pixels: a larger pen, two lines, an outline.
Needs Pillow and resvg (tools/make_elfilesicons.py keeps one in build/elfilesicons-cache).

    python textapp/make_icon.py path/to/resvg.exe
"""
import os
import subprocess
import sys
import tempfile

from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
SIZES = [16, 20, 24, 32, 40, 48, 64, 96, 128, 256]


def small(s):
    left, right, top, bottom = round(s * .09), round(s * .81), round(s * .04), s - round(s * .04)
    t = max(2, round(s / 11))          # a line of text
    x, y = left + round(s * .17), top + round(s * .19)
    lines = "".join('<rect x="%d" y="%d" width="%d" height="%d" fill="#8d9bad"/>' % (x, y + i * 2 * t, w, t)
                    for i, w in enumerate((right - left - 2 * (x - left), round(s * .22))))
    k = s / 16
    at = 'transform="translate(%.2f %.2f) rotate(-45) scale(%.3f)"' % (s * .37, s * .86, k)
    pen = ('<clipPath id="p"><rect x="%d" y="%d" width="%d" height="%d"/></clipPath><g clip-path="url(#p)">'
           '<path ' + at + ' d="M-.4 0L3.4 -2.9H14V2.9H3.4Z" fill="#fbfcfd"/></g><g ' + at + '>'
           '<path d="M.5 0L3.6 -2V2Z" fill="#33363f"/><rect x="3.4" y="-2" width="6.2" height="4" fill="#1f7fdb"/>'
           '<path d="M9.6 -2H11.2Q12.2 -2 12.2 -1V1Q12.2 2 11.2 2H9.6Z" fill="#fbbd3a"/></g>') % (left + 1, top + 1, right - left - 1, bottom - top - 2)
    return ('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 %d %d"><rect x="%.1f" y="%.1f" width="%d" height="%d" rx="%.1f" '
            'fill="#fbfcfd" stroke="#93a0b1"/>%s%s</svg>') % (s, s, left + .5, top + .5, right - left - 1, bottom - top - 1, s * .1, lines, pen)


def main():
    images = []
    with tempfile.TemporaryDirectory() as tmp:
        for s in SIZES:
            svg = os.path.join(HERE, "litepad.svg")
            if s < 32:
                svg = os.path.join(tmp, "small.svg")
                with open(svg, "w") as f:
                    f.write(small(s))
            png = os.path.join(tmp, "%d.png" % s)
            subprocess.run([os.path.abspath(sys.argv[1]), "-w", str(s), "-h", str(s), svg, png], check=True)
            with Image.open(png) as im:
                images.append(im.convert("RGBA").copy())
    images[-1].save(os.path.join(HERE, "litepad.ico"), sizes=[(s, s) for s in SIZES], append_images=images[:-1])


if __name__ == "__main__":
    main()
