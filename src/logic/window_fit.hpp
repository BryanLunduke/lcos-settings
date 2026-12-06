// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef LCOS_LOGIC_WINDOW_FIT_HPP
#define LCOS_LOGIC_WINDOW_FIT_HPP

#include <algorithm>
#include <string>

namespace lcos {

// Preferred Command Center size. Width stays fixed for a given screen.
// Height may still be smaller, down to 480, but the first show uses this.
constexpr int kCommandCenterWidth = 1100;
constexpr int kCommandCenterHeight = 720;
constexpr int kCommandCenterNarrowWidth = 760;
constexpr int kCommandCenterMinHeight = 480;
constexpr int kCommandCenterCompactBelow = 860;
// Title bar and borders the window manager adds around the window. The
// work area has to hold them too, or the footer ends up below the screen
// edge on an 800x600 display (TEST-PASS H4).
constexpr int kFrameAllowance = 40;

struct ScreenFit {
  int width = kCommandCenterWidth;
  int height = kCommandCenterHeight;
  bool compact = false;
};

// `reported_w` and `reported_h` are the monitor work area. GTK usually
// reports that in application pixels. A scale-2 session on a 1920×1200
// screen sometimes reports the device size (1920×1200) instead. Either
// way the returned size is in application pixels and its device size
// stays on that screen. The width is not a user resize handle.
inline ScreenFit fit_command_center(int reported_w, int reported_h, int scale) {
  if (reported_w < 1) {
    reported_w = 1920;
  }
  if (reported_h < 1) {
    reported_h = 1200;
  }
  scale = std::max(1, scale);
  int work_w = reported_w;
  int work_h = reported_h;
  // Wider than 1600 at scale 2 is the device width (1920), not the
  // 960 application pixels a scaled screen usually reports.
  if (scale > 1 && work_w >= 1600 && work_w / scale >= 320) {
    work_w /= scale;
    work_h = std::max(240, work_h / scale);
  }
  const int max_w = std::max(320, work_w - 8);
  const int max_h = std::max(240, work_h - kFrameAllowance);
  int width = std::min(kCommandCenterWidth, max_w);
  if (work_w <= 800) {
    width = std::min(kCommandCenterNarrowWidth, max_w);
  }
  ScreenFit fit;
  fit.width = width;
  fit.height = std::min(kCommandCenterHeight, max_h);
  fit.compact = fit.width < kCommandCenterCompactBelow;
  return fit;
}

// Footer sentence. Zero changes must not claim that Cancel restores
// something. Overview with nothing pending keeps the quick-settings line.
// A toggle that was put back is zero, so it uses this same sentence.
// Live pages (Network, Printers, Bluetooth, Sound) act at once, so with
// nothing pending the footer offers Close and says so.
inline std::string visit_status_text(int changes, bool overview, bool live);

inline std::string visit_status_text(int changes, bool overview) {
  if (changes < 0) {
    changes = 0;
  }
  if (changes == 0 && overview) {
    return "Quick settings apply right away.";
  }
  if (changes == 0) {
    return "No unsaved changes.";
  }
  if (changes == 1) {
    return "●  1 unsaved change. Cancel restores it. OK and Apply keep it.";
  }
  return "●  " + std::to_string(changes) +
         " unsaved changes. Cancel restores them. OK and Apply keep them.";
}

inline std::string visit_status_text(int changes, bool overview, bool live) {
  if (live && !overview) {
    if (changes <= 0) {
      return "Changes on this page take effect right away.";
    }
    return changes == 1 ? "●  1 unsaved change. Close asks whether to keep it."
                        : "●  " + std::to_string(changes) + " unsaved changes. Close asks whether to keep them.";
  }
  return visit_status_text(changes, overview);
}

}  // namespace lcos

#endif
