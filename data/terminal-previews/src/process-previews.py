#!/usr/bin/env python3
# Turns capture-previews.sh / capture-warmup.sh output into the page's pictures.
# usage: process-previews.py RAWDIR OUTDIR [BUDGET_KB]
#
# The only things done to a capture are: cut off the 3 menu-bar rows at the top (capture-shot.sh squeezes the
# menu bar to 3 logical px), cut a window out of a bigger capture (cursor tiles), skip frames (power-on), and
# save it as PNG or JPEG (4:4:4, no chroma subsampling), whichever is smaller. No resizing, no filtering.
# A level that matches the one below it (Plain has no effects) is not written; the page uses the lower one.
import glob
import io
import os
import sys

from PIL import Image, ImageChops, ImageStat

RAW, OUT = sys.argv[1], sys.argv[2]
BUDGET = int(sys.argv[3]) * 1024 if len(sys.argv) > 3 else 3000 * 1024
HERE = os.path.dirname(os.path.abspath(__file__))
MENU = 3  # menu-bar rows (logical px) at the top of each capture
BIG, CARD, ROW = (336, 252), (112, 84), (72, 54)

looks = []
for line in open(os.path.join(HERE, "looks.tsv")):
    if line.strip() and not line.startswith("#"):
        looks.append(line.split("\t")[0])


def load(path, size, scale):
    im = Image.open(path).convert("RGB")
    want = (size[0] * scale, (size[1] + MENU) * scale)
    if im.size != want:
        sys.exit("%s is %dx%d, expected %dx%d" % (path, im.size[0], im.size[1], want[0], want[1]))
    return im.crop((0, MENU * scale, im.size[0], im.size[1]))


def same(a, b):
    return sum(ImageStat.Stat(ImageChops.difference(a, b)).mean) / 3 < 0.3


jobs = []  # (name, image)
for look in looks:
    for scale in (1, 2):
        suf = "@2x" if scale == 2 else ""
        for kind, size in (("big", BIG), ("card", CARD)):
            prev = None
            for lv in (0, 50, 100):
                im = load(os.path.join(RAW, "%s-%s-%d%s.png" % (kind, look, lv, suf)), size, scale)
                if prev is not None and same(im, prev):
                    continue
                jobs.append(("%s-%s-%d%s" % (kind, look, lv, suf), im))
                prev = im
        jobs.append(("row-%s%s" % (look, suf), load(os.path.join(RAW, "row-%s%s.png" % (look, suf)), ROW, scale)))

# Cursor tiles: a 64 x 32 window around the prompt of the DEC VT220 capture.
for scale in (1, 2):
    suf = "@2x" if scale == 2 else ""
    shots = {s: load(os.path.join(RAW, "cursor-%s%s.png" % (s, suf)), BIG, scale) for s in ("block", "underline", "bar")}
    x0, y0, x1, y1 = ImageChops.difference(shots["block"], shots["bar"]).convert("L").point(
        lambda v: 255 if v > 40 else 0).getbbox()
    # The block cursor fills one character cell: start the tile 5 cells (plus the 2 px a bar cursor takes) before it so no letter is cut in half.
    left, top = x0 - 42 * scale, (y0 + y1) // 2 - 16 * scale
    for shape, im in shots.items():
        jobs.append(("cursor-%s%s" % (shape, suf), im.crop((left, top, left + 64 * scale, top + 32 * scale))))

# Power-on frames: the distinct frames of the 120 fps recording, from the first one on the screen to the last
# change. The four shown are the first, the ones 20 % and 47 % of the way in, and the last.
for scale in (1, 2):
    suf = "@2x" if scale == 2 else ""
    files = sorted(glob.glob(os.path.join(RAW, "warm%d" % scale, "f-*.png")))
    frames = []
    for f in files:
        im = Image.open(f).convert("RGB")
        if not frames or not same(im, frames[-1]):
            if ImageStat.Stat(im).mean[0] > 1.0:
                frames.append(im)
    n = len(frames)
    # Line (a bright band), Opens (the band grows into the screen), Glow (the text flashes up), Ready.
    picks = [frames[int(round(f * (n - 1)))] for f in (0.0, 0.2, 0.47, 1.0)]
    for k, im in enumerate(picks, 1):
        w, h = im.size
        jobs.append(("warm-%d%s" % (k, suf), im.crop((0, MENU * scale, w, h))))


def encode(im, quality):
    colors = im.getcolors(256)
    png = io.BytesIO()
    (im.quantize(256, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.NONE) if colors else im).save(png, "PNG", optimize=True)
    jpg = io.BytesIO()
    im.save(jpg, "JPEG", quality=quality, subsampling=0, optimize=True)
    if len(png.getvalue()) <= len(jpg.getvalue()):
        return ".png", png.getvalue()
    return ".jpg", jpg.getvalue()


best = None
for quality in (95, 93, 91, 89, 87, 85, 83):
    encoded = [(name,) + encode(im, quality) for name, im in jobs]
    total = sum(len(e[2]) for e in encoded)
    print("quality %d: %d files, %.0f KB" % (quality, len(encoded), total / 1024))
    best = encoded
    if total <= BUDGET:
        break
os.makedirs(OUT, exist_ok=True)
for old in glob.glob(os.path.join(OUT, "*.png")) + glob.glob(os.path.join(OUT, "*.jpg")):
    os.remove(old)
for name, ext, data in best:
    open(os.path.join(OUT, name + ext), "wb").write(data)
print("wrote %d files, %.0f KB" % (len(best), sum(len(e[2]) for e in best) / 1024))
