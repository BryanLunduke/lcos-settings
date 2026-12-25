// SPDX-License-Identifier: GPL-3.0-or-later

#include "application.hpp"

#include "display_minimal.hpp"
#include "logic/page_ids.hpp"
#include "main_window.hpp"
#include "widgets/drawn_controls.hpp"

#include <gdk/gdkx.h>
#include <glib-unix.h>

#include <string>
#include <vector>

#include <gdk-pixbuf/gdk-pixbuf.h>
#include <gdkmm/pixbuf.h>
#include <gdkmm/screen.h>
#include <glibmm/main.h>
#include <glibmm/miscutils.h>
#include <gtk/gtk.h>
#include <gtkmm/cssprovider.h>
#include <gtkmm/stylecontext.h>

#include <cairomm/context.h>
#include <cairomm/surface.h>


namespace lcos {
namespace {

constexpr const char* kAppId = "org.lunduke.LcosSettings";

// GTK's Adwaita CSS loads assets/check-symbolic.svg for a checked box. When
// the SVG pixbuf loader is missing, that prints "Could not load a pixbuf"
// on every launch. Fall back to a PNG check so the warning never appears.
void install_check_fallback(const Glib::RefPtr<Gdk::Screen>& screen) {
  bool svg_ok = false;
  try {
    auto pix = Gdk::Pixbuf::create_from_resource(
        "/org/gtk/libgtk/theme/Adwaita/assets/check-symbolic.svg");
    svg_ok = static_cast<bool>(pix);
  } catch (const Glib::Error&) {
    svg_ok = false;
  }
  if (svg_ok) {
    return;
  }
  // Keep the check in memory. Nothing is written to disk, so a symlinked
  // cache file cannot redirect the write and a read-only or full home
  // directory cannot stop startup. Any failure only loses the fallback
  // glyph; it never aborts the launch.
  //
  // GTK3 CSS parses url("data:...") without complaint but never paints it,
  // so the PNG is decoded into a pixbuf and registered as a built-in icon,
  // which -gtk-icontheme() draws the same way the old file URL did.
  try {
    auto surface = Cairo::ImageSurface::create(Cairo::FORMAT_ARGB32, 16, 16);
    auto cr = Cairo::Context::create(surface);
    cr->set_source_rgba(0, 0, 0, 0);
    cr->paint();
    cr->set_source_rgb(0.15, 0.15, 0.15);
    cr->set_line_width(2.0);
    cr->move_to(3.0, 8.5);
    cr->line_to(6.5, 12.0);
    cr->line_to(13.0, 4.0);
    cr->stroke();
    std::string png;
    surface->write_to_png_stream([&png](const unsigned char* bytes, unsigned int length) {
      png.append(reinterpret_cast<const char*>(bytes), length);
      return CAIRO_STATUS_SUCCESS;
    });
    if (png.empty() || surface->get_status() != CAIRO_STATUS_SUCCESS) {
      return;
    }
    GInputStream* input = g_memory_input_stream_new_from_data(png.data(), static_cast<gssize>(png.size()), nullptr);
    GError* error = nullptr;
    GdkPixbuf* pixbuf = gdk_pixbuf_new_from_stream(input, nullptr, &error);
    g_object_unref(input);
    if (pixbuf == nullptr) {
      g_clear_error(&error);
      return;
    }
    G_GNUC_BEGIN_IGNORE_DEPRECATIONS
    gtk_icon_theme_add_builtin_icon("lcos-settings-check-fallback", 16, pixbuf);
    G_GNUC_END_IGNORE_DEPRECATIONS
    g_object_unref(pixbuf);
    auto css = Gtk::CssProvider::create();
    css->load_from_data(
        "check:checked, check:indeterminate { -gtk-icon-source: "
        "-gtk-icontheme(\"lcos-settings-check-fallback\"); }");
    Gtk::StyleContext::add_provider_for_screen(screen, css, GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
  } catch (...) {
  }
}

void install_css() {
  auto screen = Gdk::Screen::get_default();
  if (!screen) {
    return;
  }
  install_check_fallback(screen);
  auto css = Gtk::CssProvider::create();
  css->load_from_data("combobox { -GtkComboBox-appears-as-list: true; } .lcos-sidebar {   background-color: mix(@theme_bg_color, @theme_fg_color, 0.06);   color: @theme_fg_color;   border-right: 1px solid alpha(@theme_fg_color, 0.18);   padding: 10px 4px 2px 8px; } .lcos-sidebar scrolledwindow, .lcos-sidebar viewport, .lcos-sidebar list {   background-image: none;   background-color: transparent;   border-style: none;   color: @theme_fg_color; } .lcos-sidebar row {   background-color: transparent;   background-image: none;   border-image: none;   border-style: none;   border-width: 0;   border-radius: 7px;   min-height: 28px;   margin: 0 6px 0 0;   padding: 0; } entry.lcos-search {   min-height: 28px;   margin: 0 6px 6px 0;   color: @theme_text_color;   background-color: @theme_base_color;   background-image: none;   border-image: none;   border: 1px solid alpha(@theme_fg_color, 0.28);   border-radius: 4px; } entry.lcos-search placeholder { color: alpha(@theme_fg_color, 0.45); } .lcos-sidebar row label { color: @theme_fg_color; } .lcos-sidebar row.lcos-nav:hover:not(:selected) {   background-color: alpha(@theme_selected_bg_color, 0.22); } .lcos-sidebar row.lcos-nav:selected {   border-image: none;   border-width: 0;   background-color: @theme_selected_bg_color;   background-image: none;   border-radius: 7px;   color: @theme_selected_fg_color; } .lcos-sidebar row.lcos-nav:selected label { color: @theme_selected_fg_color; } .lcos-sidebar row.lcos-section {   min-height: 22px;   background-image: none;   background-color: transparent;   border-style: none;   margin: 0;   padding: 0;   border-radius: 0;   box-shadow: none; } .lcos-sidebar row.lcos-section label {   color: alpha(@theme_fg_color, 0.62);   font-weight: 700;   font-size: 12.5px; } .lcos-title { font-size: 19px; font-weight: 700; color: @theme_fg_color; } .lcos-subtitle { color: alpha(@theme_fg_color, 0.72); font-size: 12.5px; } .lcos-group-title { font-weight: 700; font-size: 12.5px; color: @theme_fg_color; } separator.lcos-rule {   background-color: alpha(@theme_fg_color, 0.18);   background-image: none;   border: none;   min-height: 1px; } .lcos-kicker { font-weight: 700; color: alpha(@theme_fg_color, 0.62); font-size: 12.5px; } .lcos-version { font-size: 26px; font-weight: 700; color: @theme_fg_color; } .lcos-host { font-size: 13px; color: @theme_fg_color; } .lcos-fact { font-size: 11.5px; color: @theme_fg_color; } .lcos-faint { color: alpha(@theme_fg_color, 0.62); } .lcos-dim { color: alpha(@theme_fg_color, 0.72); } .lcos-strong { font-weight: 700; color: @theme_fg_color; } .lcos-user-name { font-size: 16px; font-weight: 700; color: @theme_fg_color; } .lcos-dialog-title { font-size: 15px; font-weight: 700; color: @theme_fg_color; } .lcos-dot { color: #e08a2c; font-size: 12px; } .lcos-footer {   background-color: mix(@theme_bg_color, @theme_fg_color, 0.05);   color: @theme_fg_color;   border-top: 1px solid alpha(@theme_fg_color, 0.16);   min-height: 52px;   padding: 0 24px; } .lcos-footer label { color: @theme_fg_color; } button.lcos-action {   min-width: 86px;   min-height: 28px;   padding: 0 14px;   border-radius: 4px;   border-image: none;   border-style: solid;   border-width: 1px;   border-color: alpha(@theme_fg_color, 0.35); } button.lcos-action label { color: @theme_fg_color; } button.lcos-action.lcos-primary:not(:disabled) {   font-weight: 700;   border-color: shade(@theme_selected_bg_color, 0.75);   background-color: @theme_selected_bg_color;   background-image: none; } button.lcos-action.lcos-primary:not(:disabled) label { color: @theme_selected_fg_color; } button.lcos-action:disabled label { color: alpha(@theme_fg_color, 0.4); } box.lcos-card {   background-color: transparent;   background-image: none;   border: none;   border-image: none;   padding: 18px 24px 18px 18px;   color: @theme_fg_color; } .lcos-quick {   border-left: 1px solid alpha(@theme_fg_color, 0.18);   padding-left: 18px;   min-width: 0;   color: @theme_fg_color; } .lcos-quick.lcos-quick-below { border-left: none; border-top: 1px solid alpha(@theme_fg_color, 0.18); padding-left: 0; padding-top: 12px; margin-top: 8px; } .lcos-quick label { color: @theme_fg_color; } .lcos-infobar {   background-color: alpha(#e0b84a, 0.28);   border: 1px solid alpha(#b8860b, 0.85);   border-radius: 6px;   padding: 9px 12px;   color: @theme_fg_color; } .lcos-infobar label { color: @theme_fg_color; } .lcos-infobar-icon {   background-color: #e08a2c;   color: #ffffff;   font-weight: 700;   border-radius: 11px;   min-width: 22px;   min-height: 22px;   padding: 2px; } .lcos-infobar-detail { color: @theme_fg_color; font-size: 11.5px; } button.lcos-primary:not(:disabled) {   font-weight: 700;   background-color: @theme_selected_bg_color;   background-image: none;   border-color: shade(@theme_selected_bg_color, 0.75); } button.lcos-primary:not(:disabled) label { color: @theme_selected_fg_color; } button.lcos-danger:not(:disabled) {   font-weight: 700;   background-color: #a8382d;   background-image: none;   border-color: #7a241c; } button.lcos-danger:not(:disabled) label { color: #ffffff; } .lcos-linked button { border-radius: 0; margin-left: -1px; } .lcos-linked button:first-child { border-radius: 4px 0 0 4px; margin-left: 0; } .lcos-linked button:last-child { border-radius: 0 4px 4px 0; } button.lcos-on:not(:disabled) {   font-weight: 700;   background-color: @theme_selected_bg_color;   background-image: none;   border-color: shade(@theme_selected_bg_color, 0.75); } button.lcos-on:not(:disabled) label { color: @theme_selected_fg_color; } button.lcos-tcard {   background-color: @theme_base_color;   color: @theme_text_color;   border-image: none;   border-style: solid;   border-width: 1px;   border-color: alpha(@theme_fg_color, 0.22);   border-radius: 8px;   padding: 6px; } button.lcos-tcard label { color: @theme_text_color; } button.lcos-tcard-selected {   border-color: @theme_selected_bg_color;   box-shadow: 0 0 0 2px alpha(@theme_selected_bg_color, 0.75); } .lcos-check {   background-color: @theme_selected_bg_color;   color: @theme_selected_fg_color;   border-radius: 11px;   min-width: 18px;   min-height: 18px; } button.lcos-tile {   border-radius: 7px;   min-height: 80px;   padding: 12px 4px 6px;   border: 1px solid transparent;   border-image: none;   background-image: none;   box-shadow: none;   color: @theme_fg_color; } button.lcos-tile label { color: @theme_fg_color; } button.lcos-tile:hover {   background-color: alpha(@theme_selected_bg_color, 0.12);   border-color: alpha(@theme_fg_color, 0.2); } .lcos-tile-label { font-size: 11.5px; color: @theme_fg_color; } .lcos-volume scale { min-width: 72px; min-height: 24px; padding: 2px 0; } .lcos-link { color: @theme_selected_bg_color; } .lcos-row-sub { color: alpha(@theme_fg_color, 0.62); font-size: 11px; } scrolledwindow.lcos-users, list.lcos-users, scrolledwindow.lcos-list, scrolledwindow.lcos-list treeview.view {   background-color: @theme_base_color;   color: @theme_text_color; } list.lcos-users row { border-radius: 5px; margin: 1px 2px; padding: 0; } list.lcos-users row:selected, scrolledwindow.lcos-list treeview.view:selected, scrolledwindow.lcos-list treeview.view:selected:focus {   background-color: @theme_selected_bg_color;   color: @theme_selected_fg_color; } list.lcos-users row:selected label, scrolledwindow.lcos-list treeview.view:selected {   color: @theme_selected_fg_color; } list.lcos-users row:selected .lcos-row-sub { color: @theme_selected_fg_color; } button.lcos-infobar { min-height: 28px; padding: 0 14px; border-radius: 4px; border-image: none; } button.lcos-infobar label { color: @theme_fg_color; } notebook header tabs tab { padding: 6px 14px; } button.lcos-link-button {   background-image: none;   background-color: transparent;   border: none;   border-image: none;   box-shadow: none;   color: @theme_selected_bg_color;   padding: 0 2px;   min-width: 0;   min-height: 0;   font-weight: 400; } button.lcos-link-button label { color: @theme_selected_bg_color; } box.lcos-sections button, stackswitcher.lcos-sections button {   min-width: 0;   min-height: 26px;   padding: 2px 12px;   border-image: none;   border-style: solid;   border-width: 1px;   border-color: alpha(@theme_fg_color, 0.35);   margin-left: -1px;   border-radius: 0;   font-weight: 400;   color: @theme_fg_color; } box.lcos-sections button label, stackswitcher.lcos-sections button label { color: @theme_fg_color; } box.lcos-sections button:first-child, stackswitcher.lcos-sections button:first-child {   border-radius: 4px 0 0 4px;   margin-left: 0; } box.lcos-sections button:last-child, stackswitcher.lcos-sections button:last-child {   border-radius: 0 4px 4px 0; } box.lcos-sections button.lcos-on, stackswitcher.lcos-sections button:checked {   font-weight: 700;   border-color: shade(@theme_selected_bg_color, 0.75);   background-color: @theme_selected_bg_color;   background-image: none; } box.lcos-sections button.lcos-on label, stackswitcher.lcos-sections button:checked label {   color: @theme_selected_fg_color; } scrolledwindow.lcos-list { border: 1px solid alpha(@theme_fg_color, 0.2); border-radius: 6px; }  switch:focus, combobox:focus { outline: 2px solid @theme_selected_bg_color; outline-offset: 2px; } switch:checked:focus { outline-color: @theme_fg_color; } check, radio { margin-right: 6px; } calendar:disabled { opacity: 0.48; } calendar:disabled label, spinbutton:disabled, spinbutton:disabled entry, entry:disabled { color: alpha(@theme_text_color, 0.5); } entry:disabled, spinbutton:disabled { background-color: mix(@theme_base_color, @theme_bg_color, 0.45); background-image: none; } entry.lcos-search placeholder { color: alpha(@theme_fg_color, 0.72); }");
  Gtk::StyleContext::add_provider_for_screen(screen, css,
                                             GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
  auto extra = Gtk::CssProvider::create();
  extra->load_from_data(
      ".lcos-sidebar row.lcos-nav:focus { box-shadow: inset 0 0 0 2px alpha(@theme_selected_bg_color, 0.9); }"
      "flowboxchild.lcos-wallpaper, flowboxchild.lcos-wallpaper:selected, flowboxchild.lcos-wallpaper:selected:focus {"
      "  background-color: transparent; background-image: none; box-shadow: none; outline: none; border-radius: 5px; }"
      "flowboxchild.lcos-wallpaper.lcos-picked {"
      "  background-color: alpha(@theme_selected_bg_color, 0.22); background-image: none;"
      "  box-shadow: inset 0 0 0 2px @theme_selected_bg_color; }"
      "flowboxchild.lcos-wallpaper label.lcos-thumb-name,"
      "flowboxchild.lcos-wallpaper:selected label.lcos-thumb-name,"
      "flowboxchild.lcos-wallpaper.lcos-picked label.lcos-thumb-name {"
      "  color: @theme_text_color; }"
      "scale.lcos-scale trough { margin-top: 4px; margin-bottom: 4px; margin-right: 12px; }"
      "scale.lcos-scale label { min-width: 2.6em; }"
      "button.lcos-scale-preset { min-width: 0; padding: 0 8px; }"
      "button.lcos-scale-preset label { padding: 0; }"
      "label.lcos-note { font-size: 11.5px; }"
      ".lcos-empty { margin-top: 8px; margin-bottom: 8px; }"
      "box.lcos-group {"
      "  background-color: alpha(@theme_base_color, 0.7);"
      "  background-image: none;"
      "  border: 1px solid alpha(@theme_fg_color, 0.12);"
      "  border-radius: 8px;"
      "  padding: 8px 14px 10px 8px;"
      "  margin-top: 0;"
      "}"
      "box.lcos-group label.lcos-group-title { margin-left: 4px; }"
      "label.lcos-badge {"
      "  font-size: 11px;"
      "  font-weight: 700;"
      "  padding: 1px 8px;"
      "  border-radius: 9px;"
      "  background-color: alpha(@theme_fg_color, 0.08);"
      "  border: 1px solid alpha(@theme_fg_color, 0.18);"
      "}"
      "label.lcos-badge-busy { color: #1d4f86; }"
      "label.lcos-badge-paused { color: #8a5a12; }"
      "label.lcos-badge-on {"
      "  color: mix(@theme_selected_bg_color, @theme_fg_color, 0.45);"
      "  background-color: alpha(@theme_selected_bg_color, 0.16);"
      "  border-color: alpha(@theme_selected_bg_color, 0.6);"
      "}"
      // The chosen printer or saved connection: a light tint, so the row's
      // text, pills, and buttons keep their normal colours.
      "scrolledwindow.lcos-list list.lcos-select row:selected {"
      "  background-color: alpha(@theme_selected_bg_color, 0.2); }"
      "button.lcos-row-action {"
      "  min-height: 24px; min-width: 0; padding: 0 10px;"
      "  border-image: none; border-style: solid; border-width: 1px;"
      "  border-color: alpha(@theme_fg_color, 0.32); border-radius: 4px;"
      "  background-color: @theme_bg_color; background-image: none; }"
      "button.lcos-row-action:hover { background-color: shade(@theme_bg_color, 1.06); }"
      "button.lcos-row-action label { color: @theme_fg_color; }"
      "button.lcos-row-action:disabled label { color: alpha(@theme_fg_color, 0.4); }"
      "button.lcos-row-more { padding: 0 7px; }"
      // UI clean-up 12/7: Connect and Disconnect, Pair, Options… share a
      // minimum width so a column of row buttons lines up.
      "button.lcos-row-action:not(.lcos-row-more) { min-width: 64px; }"
      "button.lcos-mute { padding: 2px 4px; min-width: 0; min-height: 0; }"
      "label.lcos-code { font-size: 26px; font-weight: 700; letter-spacing: 2px; color: @theme_fg_color; }"
      "expander.lcos-more title label { color: @theme_fg_color; }"
      // Terminal page.
      "label.lcos-term-small { font-size: 11.5px; }"
      "separator.lcos-term-rule { background-color: alpha(@theme_fg_color, 0.10); min-height: 1px;"
      "  background-image: none; border: none; margin: 2px 0; }"
      "button.lcos-tcard.lcos-term-row { padding: 6px 10px 6px 6px; }"
      // The Terminal window drawn around the big preview (the picture inside
      // is a real capture and is never styled).
      "box.lcos-term-window { border: 1px solid alpha(#000000, 0.6); border-radius: 6px 6px 0 0;"
      "  background-color: @theme_bg_color; box-shadow: 0 2px 7px alpha(#000000, 0.28); }"
      "box.lcos-term-titlebar { min-height: 24px; padding: 0 6px; border-radius: 5px 5px 0 0;"
      "  background-image: linear-gradient(to bottom, shade(@theme_selected_bg_color, 1.18),"
      "  shade(@theme_selected_bg_color, 0.92)); border-bottom: 1px solid alpha(#000000, 0.4); }"
      "label.lcos-term-title { color: #ffffff; font-weight: 700; font-size: 12px; text-shadow: 0 1px 0 alpha(#000000, 0.4); }"
      "box.lcos-term-wbtn { min-width: 13px; min-height: 13px; margin: 5px 2px; border-radius: 3px;"
      "  border: 1px solid alpha(#000000, 0.5);"
      "  background-image: linear-gradient(to bottom, alpha(#ffffff, 0.85), alpha(#ffffff, 0.35)); }"
      "box.lcos-term-menubar { min-height: 22px; padding: 0 4px; background-color: mix(@theme_bg_color, @theme_base_color, 0.45);"
      "  border-bottom: 1px solid alpha(@theme_fg_color, 0.22); }"
      "label.lcos-term-menu { color: @theme_fg_color; padding: 0 8px; font-size: 12px; }"
      "box.lcos-term-swatch { background-color: mix(@theme_base_color, @theme_fg_color, 0.06);"
      "  border-radius: 5px; padding: 6px 8px; min-height: 44px; }"
      "label.lcos-term-blank { background-color: mix(@theme_base_color, @theme_fg_color, 0.10);"
      "  border-radius: 4px; color: alpha(@theme_text_color, 0.7); font-size: 11px; }"
      "label.lcos-term-error { color: @theme_fg_color; background-color: alpha(#e0b84a, 0.28);"
      "  border: 1px solid alpha(#b8860b, 0.85); border-radius: 6px; padding: 8px 12px; }"
      "box.lcos-actions { margin-top: 8px; }"
      "levelbar.lcos-meter trough {"
      "  min-height: 16px;"
      "  background-color: mix(@theme_bg_color, @theme_fg_color, 0.16);"
      "  background-image: none;"
      "  border: 1px solid alpha(@theme_fg_color, 0.28);"
      "  border-radius: 3px;"
      "}"
      "levelbar.lcos-meter block.empty {"
      "  background-color: transparent;"
      "  background-image: none;"
      "  border: none;"
      "}"
      "levelbar.lcos-meter block.filled,"
      "levelbar.lcos-meter block.filled.low,"
      "levelbar.lcos-meter block.filled.high,"
      "levelbar.lcos-meter block.filled.full {"
      "  background-color: @theme_selected_bg_color;"
      "  background-image: linear-gradient(to bottom,"
      "      shade(@theme_selected_bg_color, 1.18),"
      "      shade(@theme_selected_bg_color, 0.86));"
      "  border: 1px solid shade(@theme_selected_bg_color, 0.72);"
      "  border-radius: 2px;"
      "  min-height: 12px;"
      "}"
      "button.lcos-tile { min-height: 64px; padding: 4px 4px 2px; }"
      "box.lcos-card { padding: 10px 16px 8px 12px; }"
      "flowbox, flowboxchild { background-color: transparent; background-image: none; border-style: none; }"
      ".lcos-group flowbox { background-color: transparent; }"
      "scrolledwindow.lcos-list, scrolledwindow.lcos-list viewport, scrolledwindow.lcos-list list,"
      " scrolledwindow.lcos-list list row {"
      "  background-color: @theme_base_color; background-image: none; color: @theme_text_color; }"
      "scrolledwindow.lcos-list list row:disabled {"
      "  background-color: @theme_base_color; color: alpha(@theme_fg_color, 0.45); }"
      ".lcos-volume label { min-width: 3.2em; margin-left: 8px; }"
      "scale.lcos-scale label { margin-left: 10px; min-width: 3em; }"
      // UI clean-up 12/7: every form slider gives its value the same width,
      // so the troughs on one card end at the same x.
      "scale.lcos-form-scale value { min-width: 3.6em; }"
      // TEST-PASS L13/L14: one value width for every sound slider and the
      // input level, so their troughs are the same length.
      "scale.lcos-sound-scale value { min-width: 6.5em; margin-left: 8px; }"
      "label.lcos-sound-value { min-width: 6.5em; margin-left: 8px; }"
      "scale.lcos-sound-scale trough { margin-right: 0; }"
      // TEST-PASS L15: the theme's dashed focus ring is inset 2 px, which on
      // a 3 px trough reads as a hatched bar. Draw it around the trough.
      "scale trough { outline-offset: 3px; }"
      // TEST-PASS L43: the theme paints every disabled widget's background
      // grey; on a slider that is a band across the whole row.
      "scale:disabled { background-color: transparent; background-image: none; }"
      // The same for a disabled checkbox or radio: no grey band across the
      // card behind "Keep urgent windows blinking repeatedly".
      "checkbutton:disabled, radiobutton:disabled { background-color: transparent; background-image: none; }"
      // A gutter between an entry's leading icon and its text (Language).
      "entry image.left { margin-right: 6px; }"
      "entry.lcos-search image { color: @theme_fg_color; }"
      // A gutter between the magnifier and "Search settings".
      "entry.lcos-search { padding-left: 6px; }"
      "entry.lcos-search image.left { margin-left: 0; margin-right: 8px; }"
      // Form mistakes: the theme's error colour as text, not the theme's
      // dark .error bar (TEST-PASS L21).
      "label.lcos-error { color: @error_color; font-weight: 700; background-image: none;"
      "  background-color: transparent; }");
  Gtk::StyleContext::add_provider_for_screen(screen, extra,
                                             GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
}

}  // namespace

Glib::RefPtr<Application> Application::create() {
  return Glib::RefPtr<Application>(new Application());
}

Application::Application()
    : Gtk::Application(kAppId, Gio::APPLICATION_HANDLES_COMMAND_LINE) {}

void Application::on_startup() {
  Gtk::Application::on_startup();
  Gtk::Window::set_default_icon_name(kAppId);
  install_css();
  install_drawn_controls();
  std::string error;
  if (!store_.init(&error)) {
    g_warning("xfconf: %s", error.c_str());
    // Pages keep working from fallbacks. Channel traffic is skipped while
    // the store is unavailable, so a missing xfconf daemon does not print
    // GLib-GObject or GIO criticals.
  }
  g_unix_signal_add(SIGTERM, &Application::on_unix_signal, this);
  g_unix_signal_add(SIGHUP, &Application::on_unix_signal, this);
  signal_shutdown().connect([this] { rollback_live(); });
}

gboolean Application::on_unix_signal(void* data) {
  auto* app = static_cast<Application*>(data);
  if (app != nullptr) {
    app->rollback_and_quit();
  }
  return G_SOURCE_REMOVE;
}

void Application::rollback_live() {
  if (rolling_back_) {
    return;
  }
  rolling_back_ = true;
  if (window_ != nullptr) {
    window_->rollback_live_changes();
  } else {
    store_.revert_session();
  }
}

void Application::rollback_and_quit() {
  rollback_live();
  quit();
}

int Application::on_command_line(const Glib::RefPtr<Gio::ApplicationCommandLine>& command_line) {
  display_minimal_ = false;
  page_id_.clear();
  connection_.clear();
  int argc = 0;
  char** argv = command_line->get_arguments(argc);
  std::vector<std::string> args;
  for (int i = 0; i < argc; ++i) {
    args.emplace_back(argv[i] != nullptr ? argv[i] : "");
  }
  g_strfreev(argv);
  const CommandLine line = parse_command_line(args);
  if (line.help) {
    command_line->print(
        "Usage: lcos-settings [--page PAGE] [--display-minimal] [--list-pages] [--bt-agent]\n"
        "PAGE is a sidebar id such as display, sound, or power. --list-pages prints them.\n"
        "PAGE/SECTION opens that section, for example power/System or window-manager/Advanced.\n"
        "Aliases (wifi, printer, screensaver) and XFCE dialog names (xfce4-mouse-settings) work.\n"
        "An unknown PAGE opens Overview. XFCE dialog options such as -d and --socket-id are ignored.\n"
        "--display-minimal opens the hot-plug layout chooser.\n"
        "--bt-agent runs the Bluetooth pairing and file agent with no window.\n"
        "--connection UUID opens Network with that saved connection selected.\n");
    return 0;
  }
  if (line.list_pages) {
    std::string text;
    for (const auto& id : page_ids()) {
      text += id + "\n";
    }
    command_line->print(text);
    return 0;
  }
  display_minimal_ = line.display_minimal;
  page_id_ = line.page;
  connection_ = line.connection;
  activate();
  return 0;
}

void Application::open_full() {
  display_minimal_ = false;
  if (page_id_.empty()) {
    page_id_ = "display";
  }
  present_requested();
}

void Application::present_requested() {
  if (window_ != nullptr) {
    if (display_minimal_ && page_id_.empty()) {
      window_->show_page("display");
    } else if (!page_id_.empty()) {
      window_->show_page(page_id_);
    }
    if (!connection_.empty()) {
      window_->show_connection(connection_);
    }
    window_->present();
    return;
  }
  if (display_minimal_) {
    if (minimal_ != nullptr) {
      minimal_->present();
      return;
    }
    if (randr_ == nullptr) {
      randr_ = new XrandrBackend(gdk_x11_display_get_xdisplay(gdk_display_get_default()));
    }
    minimal_ = new DisplayMinimal(store_, *randr_, [this] { open_full(); });
    add_window(*minimal_);
    minimal_->signal_hide().connect([this] {
      DisplayMinimal* closing = minimal_;
      minimal_ = nullptr;
      Glib::signal_idle().connect([closing]() {
        delete closing;
        return false;
      });
    });
    minimal_->present();
    return;
  }
  if (minimal_ != nullptr) {
    minimal_->hide();
  }
  auto* window = new MainWindow(store_, page_id_);
  window_ = window;
  add_window(*window);
  window->signal_hide().connect([this, window]() {
    if (window_ == window) {
      window_ = nullptr;
    }
    Glib::signal_idle().connect([window]() {
      delete window;
      return false;
    });
  });
  if (!page_id_.empty()) {
    window->show_page(page_id_);
  }
  if (!connection_.empty()) {
    window->show_connection(connection_);
  }
  window->present();
  if (const char* dir = g_getenv("LCOS_SETTINGS_DUMP_PAGES")) {
    window->dump_pages(dir);
  }
}

void Application::on_activate() { present_requested(); }

}  // namespace lcos
