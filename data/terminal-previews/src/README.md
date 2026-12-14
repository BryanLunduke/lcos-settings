# Terminal page previews

Every picture in this folder is a screenshot of **Lunduke Terminal 1.1.0-4**
(Lunduke-Term master d56badbd), taken on a private Xvfb with software OpenGL
and the retro fonts installed. Nothing is drawn or painted over them, and the
page never resizes them: each picture is captured at the size it is shown, and
once more at twice that size (`@2x`) with `GDK_SCALE=2`, which is a real HiDPI
render of the same window (the Terminal keeps its font size in logical pixels).
The page loads `NAME@2x` when the window scale is 2 and `NAME` otherwise, and
puts it on the screen at whole pixels.

| Files | Shown as | What it is |
| --- | --- | --- |
| `big-ID-LEVEL` | 336 x 252, big preview | the whole Terminal window for each of the 19 looks, at effects strength LEVEL 0, 50 and 100 %. The page draws the Terminal's title bar and menu bar around it with GTK. The slider picks the nearest level; levels are never blended. |
| `card-ID-LEVEL` | 112 x 84, More looks and Off / Half / Full | a small real window of the look. |
| `row-ID` | 72 x 54, the monitor rows | a smaller one, at 100 %. |
| `cursor-block`, `-underline`, `-bar` | 64 x 32 | a 1:1 window around the prompt of the DEC VT220 capture, effects off. |
| `warm-1..4` | 72 x 54, the power-on strip | frames of the DEC VT220 power-on animation (a 120 fps recording). |

PNG or JPEG (4:4:4, no chroma subsampling), whichever is smaller. A level with
the same picture as the one below it (Plain has no effects) is not shipped; the
page uses the lower one. The big pictures run the look at its own bezel and
font style, with the text size picked so a few lines are easy to read; Pixel and
Commodore looks use 2x of their pixel font, not their 4x default.

## Rebuild

1. `capture-previews.sh RAWDIR` (needs Xvfb, xdotool, ffmpeg and the
   lunduke-terminal binary; `looks.tsv` has the font size, bezel size and text
   of every picture) and `capture-warmup.sh RAWDIR 1`, then `... 2`.
2. `process-previews.py RAWDIR ..` crops the 3 menu-bar rows each capture
   starts with (capture-shot.sh squeezes the real menu bar down to them), checks
   that every capture has exactly the size it should, and writes this folder.

This folder (`src/`) is not installed.
