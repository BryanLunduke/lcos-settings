# Terminal page previews

Every picture in this folder is a screenshot of **Lunduke Terminal 1.1.0-4**
(Lunduke-Term master d56badbd), taken on a private Xvfb with software OpenGL
and the retro fonts installed. Nothing is drawn or painted over.

- `look-ID-0.jpg`, `look-ID-50.jpg`, `look-ID-100.jpg`: each of the 19
  built-in looks at effects strength 0, 50 and 100 %, with
  `--effects-quality full --no-crt-animation`. The window is cropped to 4:3
  (the menu bar is cut off; Plain and Modern, which are not 4:3 windows, are
  padded with their own background) and scaled to 440 x 330.
  The Terminal page cross-fades two neighbours for the values between.
- `corner-ID-LEVEL.jpg`: the top-left 34 % of the same capture at 192 x 144,
  for the Off / Half / Full buttons, where the glow, scan lines and screen
  curve are easiest to see.
- `warmup-1..4.jpg`: frames 16, 18, 26 and 45 of a 30 fps recording of the
  DEC VT220 power-on animation (dot, line, glow, ready).
- `cursor-block|underline|bar.png`: the prompt and cursor of the DEC VT220
  look with `--cursor-shape` and `--no-cursor-blink`, 2x.

Rebuild: `capture-previews.sh RAWDIR` (needs Xvfb, xdotool, ffmpeg and the
lunduke-terminal binary), then `process-previews.py RAWDIR ..`. This folder
is not installed.
