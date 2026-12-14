#!/usr/bin/env python3
# Turns capture-previews.sh output into the page's pictures.
# usage: process-previews.py RAWDIR OUTDIR
import os
import sys

from PIL import Image, ImageChops

RAW, OUT = sys.argv[1], sys.argv[2]
LOOKS = ("plain amber green green-scanlines ibm-dos ibm-3278 vintage futuristic paper-white pixel-8bit "
         "pixel-hires-mono pixel-16bit pixel-40col ibm-5151 ibm-5153 dec-vt220 commodore-1702 apple-ii modern").split()
MENU = 27  # the menu bar rows at the top of each capture


def to_4_3(im):
    w, h = im.size
    im = im.crop((0, MENU, w, h))
    w, h = im.size
    r = w / h
    if abs(r - 4 / 3) < 0.12:
        if r > 4 / 3:
            nw = int(h * 4 / 3)
            return im.crop(((w - nw) // 2, 0, (w - nw) // 2 + nw, h))
        nh = int(w * 3 / 4)
        return im.crop((0, (h - nh) // 2, w, (h - nh) // 2 + nh))
    bg = im.getpixel((2, h - 2))
    if r > 4 / 3:
        nh = int(w * 3 / 4)
        c = Image.new("RGB", (w, nh), bg)
        c.paste(im, (0, (nh - h) // 2))
    else:
        nw = int(h * 4 / 3)
        c = Image.new("RGB", (nw, h), bg)
        c.paste(im, ((nw - w) // 2, 0))
    return c


for look in LOOKS:
    for level in (0, 50, 100):
        im = to_4_3(Image.open(os.path.join(RAW, "%s-%d.png" % (look, level))).convert("RGB"))
        w, h = im.size
        im.resize((440, 330), Image.LANCZOS).save(os.path.join(OUT, "look-%s-%d.jpg" % (look, level)),
                                                  quality=80, optimize=True, progressive=True)
        im.crop((0, 0, int(w * 0.34), int(h * 0.34))).resize((192, 144), Image.LANCZOS).save(
            os.path.join(OUT, "corner-%s-%d.jpg" % (look, level)), quality=82, optimize=True)

for k, frame in enumerate((16, 18, 26, 45), 1):
    im = Image.open(os.path.join(RAW, "warmup-%03d.png" % frame)).convert("RGB").crop((0, MENU, 750, 550))
    w, h = im.size
    nw = int(h * 4 / 3)
    im = im.crop(((w - nw) // 2, 0, (w - nw) // 2 + nw, h)).resize((160, 120), Image.LANCZOS)
    im.save(os.path.join(OUT, "warmup-%d.jpg" % k), quality=86, optimize=True)

a = Image.open(os.path.join(RAW, "cursor-block.png")).convert("RGB")
b = Image.open(os.path.join(RAW, "cursor-bar.png")).convert("RGB")
x0, y0, x1, y1 = ImageChops.difference(a, b).convert("L").point(lambda v: 255 if v > 40 else 0).getbbox()
cw, ch = x1 - x0, y1 - y0
box = (x0 - cw * 3 - 2, y0 - int(ch * 0.35), x1 + cw * 2, y1 + int(ch * 0.35))
for shape in ("block", "underline", "bar"):
    im = Image.open(os.path.join(RAW, "cursor-%s.png" % shape)).convert("RGB").crop(box)
    im.resize((im.size[0] * 2, im.size[1] * 2), Image.LANCZOS).save(os.path.join(OUT, "cursor-%s.png" % shape),
                                                                    optimize=True)
