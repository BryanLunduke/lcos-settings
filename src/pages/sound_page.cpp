// SPDX-License-Identifier: GPL-3.0-or-later

#include "pages/sound_page.hpp"
#include "i18n.hpp"

#include "logic/atomic_file.hpp"
#include "logic/sample.hpp"
#include "logic/themes.hpp"
#include "logic/volume.hpp"
#include "ui_util.hpp"

#include <glib.h>
#include <unistd.h>

#include <algorithm>
#include <fstream>

#include <gtkmm/grid.h>
#include <gtkmm/label.h>
#include <gtkmm/scrolledwindow.h>

namespace lcos {
namespace {

constexpr const char* kPulseOutput =
    "Sound needs PulseAudio, and it is not running. Output controls are turned off.";
constexpr const char* kPulseInput = "Input controls need PulseAudio, and it is not running.";
constexpr const char* kPulseRecording = "Recording controls need PulseAudio, and it is not running.";
constexpr const char* kPulsePlayback = "Playback controls need PulseAudio, and it is not running.";

// Name in the shared caption column, slider the same width as Output and
// Input volume, value on the right. The device combo and Mute share one
// trailing width so every stream row lines up.
// TEST-PASS L13/L14: every sound slider reserves the same value width
// ("Right 100%") and every row the same trailing width (device menu plus
// Mute), so Volume and Balance match and nothing reflows when a stream
// appears.
constexpr int kSoundTailWidth = 214;

// The Sound card section is excluded from automatic show_all() calls so it
// stays hidden until card data arrives. Reveal its children and the section
// itself only when profiles are available (LCOS #223).
void show_card_group(Gtk::Widget& group) {
  if (auto* container = dynamic_cast<Gtk::Container*>(&group)) {
    container->foreach ([](Gtk::Widget& child) { child.show_all(); });
  }
  group.show();
}

void even_value(Gtk::Scale& scale) {
  scale.get_style_context()->add_class("lcos-sound-scale");
}

Gtk::Box* sound_tail() {
  auto* tail = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 8));
  tail->set_size_request(kSoundTailWidth, -1);
  return tail;
}

void show_percent(Gtk::Scale& scale) {
  scale.signal_format_value().connect([](double value) {
    return std::to_string(static_cast<int>(value + (value >= 0 ? 0.5 : -0.5))) + "%";
  });
}

// Balance slider: -100 is all left, 100 all right.
void tune_balance(Gtk::Scale& scale) {
  scale.set_range(-100, 100);
  scale.set_increments(5, 20);
  scale.set_digits(0);
  scale.set_value(0);
  scale.add_mark(0, Gtk::POS_BOTTOM, "");
  scale.signal_format_value().connect([](double value) -> Glib::ustring {
    const int rounded = static_cast<int>(value + (value >= 0 ? 0.5 : -0.5));
    if (rounded == 0) {
      return "Center";
    }
    return (rounded < 0 ? "Left " : "Right ") + std::to_string(rounded < 0 ? -rounded : rounded) + "%";
  });
}

// Mute is a speaker icon at the end of its volume row, as on Overview.
void refresh_mute_icon(Gtk::ToggleButton& button) {
  const bool muted = button.get_active();
  auto* image = Gtk::manage(new Gtk::Image());
  image->set_pixel_size(16);
  if (auto pixbuf = load_legacy_pixbuf(muted ? "audio-volume-muted" : "audio-volume-high", 16)) {
    image->set(pixbuf);
  }
  button.set_image(*image);
  button.set_always_show_image(true);
  button.set_tooltip_text(muted ? "Unmute" : "Mute");
}

void style_mute(Gtk::ToggleButton& button) {
  button.set_relief(Gtk::RELIEF_NONE);
  button.set_valign(Gtk::ALIGN_CENTER);
  button.set_focus_on_click(false);
  button.get_style_context()->add_class("lcos-mute");
  refresh_mute_icon(button);
  button.signal_toggled().connect([&button] { refresh_mute_icon(button); });
}

Gtk::ToggleButton* make_mute(const Glib::ustring& accessible) {
  auto* button = Gtk::manage(new Gtk::ToggleButton());
  style_mute(*button);
  set_accessible_name(*button, accessible);
  return button;
}

Gtk::Widget* make_stream_row(const Glib::RefPtr<Gtk::SizeGroup>& tails,
                             const Glib::RefPtr<Gtk::SizeGroup>& names, const Glib::ustring& name,
                             Gtk::Scale& scale, Gtk::ComboBoxText* device, Gtk::ToggleButton& mute) {
  configure_scale(scale);
  show_percent(scale);
  even_value(scale);
  guard_scroll_unless_focused(scale);
  scale.set_valign(Gtk::ALIGN_CENTER);
  scale.set_hexpand(true);
  auto* grid = Gtk::manage(new Gtk::Grid());
  grid->set_column_spacing(12);
  grid->set_hexpand(true);
  auto* label = make_label(name);
  label->set_size_request(kFormLabelWidth, -1);
  label->set_width_chars(22);
  label->set_max_width_chars(22);
  label->set_ellipsize(Pango::ELLIPSIZE_END);
  label->set_halign(Gtk::ALIGN_START);
  label->set_valign(Gtk::ALIGN_CENTER);
  label->set_xalign(0);
  names->add_widget(*label);
  auto* tail = sound_tail();
  tail->set_halign(Gtk::ALIGN_END);
  tail->set_valign(Gtk::ALIGN_CENTER);
  if (device != nullptr) {
    device->set_valign(Gtk::ALIGN_CENTER);
    tail->pack_start(*device, Gtk::PACK_SHRINK);
  }
  mute.set_valign(Gtk::ALIGN_CENTER);
  tail->pack_end(mute, Gtk::PACK_SHRINK);
  tails->add_widget(*tail);
  grid->attach(*label, 0, 0, 1, 1);
  grid->attach(scale, 1, 0, 1, 1);
  grid->attach(*tail, 2, 0, 1, 1);
  return grid;
}

// The device volume row: slider, then the mute icon in the shared tail
// column, so it lines up with the stream rows' mute icons.
Gtk::Widget* volume_with_mute(const Glib::RefPtr<Gtk::SizeGroup>& tails, Gtk::Scale& scale,
                              Gtk::ToggleButton& mute) {
  configure_scale(scale);
  even_value(scale);
  guard_scroll_unless_focused(scale);
  auto* line = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 12));
  auto* tail = sound_tail();
  tail->set_valign(Gtk::ALIGN_CENTER);
  tail->pack_end(mute, Gtk::PACK_SHRINK);
  tails->add_widget(*tail);
  line->pack_start(scale, Gtk::PACK_EXPAND_WIDGET);
  line->pack_start(*tail, Gtk::PACK_SHRINK);
  return line;
}

Gtk::Widget* volume_with_tail(const Glib::RefPtr<Gtk::SizeGroup>& tails, Gtk::Scale& scale) {
  configure_scale(scale);
  even_value(scale);
  guard_scroll_unless_focused(scale);
  auto* line = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 12));
  auto* spacer = sound_tail();
  tails->add_widget(*spacer);
  line->pack_start(scale, Gtk::PACK_EXPAND_WIDGET);
  line->pack_start(*spacer, Gtk::PACK_SHRINK);
  return line;
}

}  // namespace

SoundPage::SoundPage(XfconfStore& store, PulseClient& pulse)
    : store_(store),
      pulse_(pulse),
      output_volume_(Gtk::ORIENTATION_HORIZONTAL),
      output_balance_(Gtk::ORIENTATION_HORIZONTAL),
      input_balance_(Gtk::ORIENTATION_HORIZONTAL),
      input_volume_(Gtk::ORIENTATION_HORIZONTAL) {
  begin_mnemonic_page();
  stream_tail_ = Gtk::SizeGroup::create(Gtk::SIZE_GROUP_HORIZONTAL);
  auto* scroll = Gtk::manage(new Gtk::ScrolledWindow());
  prepare_page_scroll(*scroll);
  auto* page = make_vbox(4);
  page->set_border_width(0);
  scroll->add(*page);
  pack_start(*scroll, Gtk::PACK_EXPAND_WIDGET);

  page->pack_start(*make_empty_state("audio-volume-muted", "Connecting to PulseAudio…", &status_),
                   Gtk::PACK_SHRINK);
  page->set_margin_bottom(16);

  auto tune = [](Gtk::Scale& scale) {
    scale.set_range(0, 150);
    scale.set_increments(1, 10);
    scale.set_digits(0);
    scale.set_value(100);
    show_percent(scale);
  };
  stream_names_ = Gtk::SizeGroup::create(Gtk::SIZE_GROUP_HORIZONTAL);
  tune(output_volume_);
  tune(input_volume_);
  output_volume_.get_style_context()->add_class("lcos-scale");
  input_volume_.get_style_context()->add_class("lcos-scale");
  set_accessible_name(output_volume_, "Output volume");
  set_accessible_name(input_volume_, "Input volume");
  style_mute(output_mute_);
  style_mute(input_mute_);
  set_accessible_name(output_mute_, "Mute output");
  set_accessible_name(input_mute_, "Mute input");
  set_accessible_name(input_meter_, "Input level");
  tune_balance(output_balance_);
  tune_balance(input_balance_);
  output_balance_.get_style_context()->add_class("lcos-scale");
  input_balance_.get_style_context()->add_class("lcos-scale");
  set_accessible_name(output_balance_, "Output balance");
  set_accessible_name(input_balance_, "Input balance");

  auto* out = make_vbox(8);
  FormGrid out_form;
  out_form.add(_("Device"), output_);
  output_port_label_ = out_form.add(_("Port"), output_port_);
  out_form.add(_("Volume"), *volume_with_mute(stream_tail_, output_volume_, output_mute_));
  output_balance_label_ = out_form.add(_("Balance"), *volume_with_tail(stream_tail_, output_balance_));
  out->pack_start(out_form.grid(), Gtk::PACK_SHRINK);
  page->pack_start(*make_frame(_("Output"), *out), Gtk::PACK_SHRINK);

  auto* in = make_vbox(8);
  FormGrid in_form;
  in_form.add(_("Device"), input_);
  input_port_label_ = in_form.add(_("Port"), input_port_);
  // TEST-PASS L12: a device without ports hides the row; show_all() on the
  // page must not bring back an empty combo.
  for (Gtk::Widget* widget : std::initializer_list<Gtk::Widget*>{&output_port_, &input_port_, output_port_label_, input_port_label_}) {
    if (widget != nullptr) {
      widget->set_no_show_all(true);
    }
  }
  in_form.add(_("Volume"), *volume_with_mute(stream_tail_, input_volume_, input_mute_));
  input_balance_label_ = in_form.add(_("Balance"), *volume_with_tail(stream_tail_, input_balance_));
  input_meter_.set_mode(Gtk::LEVEL_BAR_MODE_CONTINUOUS);
  input_meter_.set_min_value(0);
  input_meter_.set_max_value(1);
  input_meter_.set_value(0);
  input_meter_.set_hexpand(true);
  input_meter_.set_valign(Gtk::ALIGN_CENTER);
  input_meter_.set_size_request(-1, 16);
  input_meter_.get_style_context()->add_class("lcos-meter");
  meter_value_ = make_label("0%");
  // The level bar ends where the sliders' troughs end, with its value in
  // the same column (TEST-PASS L14).
  meter_value_->get_style_context()->add_class("lcos-sound-value");
  auto* meter_row = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 12));
  auto* meter_line = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 0));
  meter_line->pack_start(input_meter_, Gtk::PACK_EXPAND_WIDGET);
  meter_line->pack_start(*meter_value_, Gtk::PACK_SHRINK);
  auto* meter_spacer = sound_tail();
  stream_tail_->add_widget(*meter_spacer);
  meter_row->pack_start(*meter_line, Gtk::PACK_EXPAND_WIDGET);
  meter_row->pack_start(*meter_spacer, Gtk::PACK_SHRINK);
  in_form.add(_("Input level"), *meter_row);
  in->pack_start(in_form.grid(), Gtk::PACK_SHRINK);
  input_note_ = make_note(kPulseInput);
  input_note_->set_no_show_all(true);
  input_note_->hide();
  in->pack_start(*input_note_, Gtk::PACK_SHRINK);
  input_.set_sensitive(false);
  input_port_.set_sensitive(false);
  input_volume_.set_sensitive(false);
  input_mute_.set_sensitive(false);
  page->pack_start(*make_frame(_("Input"), *in), Gtk::PACK_SHRINK);

  auto* card = make_vbox(8);
  FormGrid card_form;
  profile_label_ = card_form.add(_("Profile"), profile_);
  card->pack_start(card_form.grid(), Gtk::PACK_SHRINK);
  card_group_ = make_frame(_("Sound card"), *card);
  card_group_->set_no_show_all(true);
  card_group_->hide();
  page->pack_start(*card_group_, Gtk::PACK_SHRINK);

  apps_ = make_vbox(6);
  page->pack_start(*make_frame(_("Applications"), *apps_), Gtk::PACK_SHRINK);
  recording_ = make_vbox(6);
  page->pack_start(*make_frame(_("Recording"), *recording_), Gtk::PACK_SHRINK);

  auto* events = make_vbox(8);
  event_sounds_.set_label(_("Event sounds"));
  input_feedback_.set_label(_("Input feedback sounds"));
  FormGrid event_form;
  event_form.add(_("Sound theme"), sound_theme_);
  event_form.add_control(event_sounds_);
  event_form.add_control(input_feedback_);
  events->pack_start(event_form.grid(), Gtk::PACK_SHRINK);
  page->pack_start(*make_frame(_("Event sounds"), *events), Gtk::PACK_SHRINK);

  output_.signal_changed().connect([this] {
    if (freeze_ > 0) {
      return;
    }
    if (const PaDevice* device = selected_sink()) {
      touch(SoundField::OutputDevice);
      pulse_.set_default_sink(device->name);
    }
    refresh();
  });
  input_.signal_changed().connect([this] {
    if (freeze_ > 0) {
      return;
    }
    if (const PaDevice* device = selected_source()) {
      touch(SoundField::InputDevice);
      pulse_.set_default_source(device->name);
    }
    refresh();
  });
  output_port_.signal_changed().connect([this] {
    if (freeze_ > 0 || output_port_.get_active_id().empty()) {
      return;
    }
    if (const PaDevice* device = selected_sink()) {
      touch(SoundField::OutputPort);
      pulse_.set_sink_port(device->index, output_port_.get_active_id());
    }
  });
  input_port_.signal_changed().connect([this] {
    if (freeze_ > 0 || input_port_.get_active_id().empty()) {
      return;
    }
    if (const PaDevice* device = selected_source()) {
      touch(SoundField::InputPort);
      pulse_.set_source_port(device->index, input_port_.get_active_id());
    }
  });
  output_volume_.signal_value_changed().connect([this] {
    if (freeze_ > 0) {
      return;
    }
    if (const PaDevice* device = selected_sink()) {
      touch(SoundField::OutputVolume);
      pulse_.set_sink_volume(device->index, static_cast<int>(output_volume_.get_value()));
    }
  });
  input_volume_.signal_value_changed().connect([this] {
    if (freeze_ > 0) {
      return;
    }
    if (const PaDevice* device = selected_source()) {
      touch(SoundField::InputVolume);
      pulse_.set_source_volume(device->index, static_cast<int>(input_volume_.get_value()));
    }
  });
  output_balance_.signal_value_changed().connect([this] {
    if (freeze_ > 0) {
      return;
    }
    if (const PaDevice* device = selected_sink()) {
      touch(SoundField::OutputVolume);
      pulse_.set_sink_balance(device->index, output_balance_.get_value() / 100.0);
    }
  });
  input_balance_.signal_value_changed().connect([this] {
    if (freeze_ > 0) {
      return;
    }
    if (const PaDevice* device = selected_source()) {
      touch(SoundField::InputVolume);
      pulse_.set_source_balance(device->index, input_balance_.get_value() / 100.0);
    }
  });
  output_balance_.signal_button_press_event().connect([this](GdkEventButton*) {
    output_balance_dragging_ = true;
    return false;
  });
  output_balance_.signal_button_release_event().connect([this](GdkEventButton*) {
    output_balance_dragging_ = false;
    return false;
  });
  input_balance_.signal_button_press_event().connect([this](GdkEventButton*) {
    input_balance_dragging_ = true;
    return false;
  });
  input_balance_.signal_button_release_event().connect([this](GdkEventButton*) {
    input_balance_dragging_ = false;
    return false;
  });
  output_mute_.signal_toggled().connect([this] {
    if (freeze_ > 0) {
      return;
    }
    if (const PaDevice* device = selected_sink()) {
      touch(SoundField::OutputMute);
      pulse_.set_sink_mute(device->index, output_mute_.get_active());
    }
  });
  input_mute_.signal_toggled().connect([this] {
    if (freeze_ > 0) {
      return;
    }
    if (const PaDevice* device = selected_source()) {
      touch(SoundField::InputMute);
      pulse_.set_source_mute(device->index, input_mute_.get_active());
    }
  });
  profile_.signal_changed().connect([this] {
    if (freeze_ > 0 || profile_.get_active_id().empty()) {
      return;
    }
    const PaDevice* device = selected_sink();
    if (device == nullptr) {
      device = selected_source();
    }
    if (device == nullptr) {
      return;
    }
    if (const PaCard* selected_card = card_for(device->card)) {
      touch(SoundField::Profile);
      pulse_.set_card_profile(selected_card->index, profile_.get_active_id());
    }
  });
  output_volume_.signal_button_press_event().connect([this](GdkEventButton*) {
    output_dragging_ = true;
    return false;
  });
  output_volume_.signal_button_release_event().connect([this](GdkEventButton*) {
    output_dragging_ = false;
    return false;
  });
  input_volume_.signal_button_press_event().connect([this](GdkEventButton*) {
    input_dragging_ = true;
    return false;
  });
  input_volume_.signal_button_release_event().connect([this](GdkEventButton*) {
    input_dragging_ = false;
    return false;
  });

  event_sounds_.signal_toggled().connect([this] {
    if (freeze_ == 0) {
      store_.set_bool("xsettings", "/Net/EnableEventSounds", event_sounds_.get_active());
    }
  });
  input_feedback_.signal_toggled().connect([this] {
    if (freeze_ == 0) {
      store_.set_bool("xsettings", "/Net/EnableInputFeedbackSounds", input_feedback_.get_active());
    }
  });
  sound_theme_.signal_changed().connect([this] {
    if (freeze_ == 0 && !sound_theme_.get_active_id().empty()) {
      store_.set_string("xsettings", "/Net/SoundThemeName", sound_theme_.get_active_id());
    }
  });

  {
    Freeze freeze(freeze_);
    const auto themes = scan_sound_themes(data_roots("sounds", false));
    const std::string current = store_.get_string("xsettings", "/Net/SoundThemeName", "default");
    bool saw = false;
    for (const auto& theme : themes) {
      sound_theme_.append(theme.id, theme.name);
      if (theme.id == current) {
        saw = true;
      }
    }
    if (!current.empty() && !saw) {
      sound_theme_.append(current, current);
    }
    sound_theme_.set_active_id(current);
    event_sounds_.set_active(store_.get_bool("xsettings", "/Net/EnableEventSounds", false));
    input_feedback_.set_active(
        store_.get_bool("xsettings", "/Net/EnableInputFeedbackSounds", false));
  }

  pulse_changed_ = pulse_.changed.connect(sigc::mem_fun(*this, &SoundPage::refresh));
  pulse_peak_ = pulse_.peak.connect([this](float level) {
    if (level < 0) {
      level = 0;
    }
    if (level > 1) {
      level = 1;
    }
    // Only redraw when the shown percentage changes. A quiet microphone
    // sends the same 0 ten times a second (TEST-PASS L4).
    const int percent = static_cast<int>(level * 100.0f + 0.5f);
    if (percent == meter_percent_) {
      return;
    }
    meter_percent_ = percent;
    input_meter_.set_value(percent / 100.0);
    if (meter_value_ != nullptr) {
      meter_value_->set_text(std::to_string(percent) + "%");
    }
  });
  pulse_.connect();
  show_all();
}

void SoundPage::on_map() {
  Gtk::Box::on_map();
  meter_on_ = true;
  pulse_.set_peak_source(peak_source_);
}

void SoundPage::on_unmap() {
  meter_on_ = false;
  pulse_.set_peak_source("");
  meter_percent_ = 0;
  input_meter_.set_value(0);
  if (meter_value_ != nullptr) {
    meter_value_->set_text("0%");
  }
  Gtk::Box::on_unmap();
}

void SoundPage::on_page_shown() {
  pulse_.connect();
  refresh();
}

void SoundPage::set_output_controls_sensitive(bool on) {
  output_.set_sensitive(on);
  output_volume_.set_sensitive(on);
  if (!on) {
    output_balance_.set_sensitive(false);
  }
  output_mute_.set_sensitive(on);
  if (!on) {
    output_port_.set_sensitive(false);
  }
}

void SoundPage::reconcile_edit() {
  if (!sound_dirty_ || !have_snapshot_) {
    return;
  }
  const std::string sink_id = output_.get_active_id();
  const bool same_sink = sink_id == output_snapshot_.name;
  if (edit_.output_device && same_sink) {
    edit_.output_device = false;
  }
  if (edit_.output_port && same_sink &&
      std::string(output_port_.get_active_id()) == output_snapshot_.port) {
    edit_.output_port = false;
  }
  if (edit_.output_mute && same_sink && output_mute_.get_active() == output_snapshot_.mute) {
    edit_.output_mute = false;
  }
  if (edit_.output_volume && same_sink) {
    if (const PaDevice* sink = selected_sink()) {
      if (sink->channel_volumes == output_snapshot_.volumes) {
        edit_.output_volume = false;
      }
    }
  }
  const std::string source_id = input_.get_active_id();
  const bool same_source = source_id == input_snapshot_.name;
  if (edit_.input_device && same_source) {
    edit_.input_device = false;
  }
  if (edit_.input_port && same_source &&
      std::string(input_port_.get_active_id()) == input_snapshot_.port) {
    edit_.input_port = false;
  }
  if (edit_.input_mute && same_source && input_mute_.get_active() == input_snapshot_.mute) {
    edit_.input_mute = false;
  }
  if (edit_.input_volume && same_source) {
    if (const PaDevice* source = selected_source()) {
      if (source->channel_volumes == input_snapshot_.volumes) {
        edit_.input_volume = false;
      }
    }
  }
  if (edit_.profile && have_profile_card_) {
    if (const PaCard* card = card_for(profile_card_)) {
      if (card->active_profile == profile_snapshot_) {
        edit_.profile = false;
      }
    }
  }
  const PulseState& state = pulse_.state();
  for (auto it = edit_.streams.begin(); it != edit_.streams.end();) {
    const StreamSnap* snap = nullptr;
    for (const auto& item : stream_snapshot_) {
      if (item.index == *it) {
        snap = &item;
        break;
      }
    }
    const PaInput* live = nullptr;
    for (const auto& input : state.inputs) {
      if (input.index == *it) {
        live = &input;
        break;
      }
    }
    if (snap != nullptr && live != nullptr && live->mute == snap->mute &&
        live->channel_volumes == snap->volumes && sink_name_for(live->sink) == snap->sink) {
      it = edit_.streams.erase(it);
    } else {
      ++it;
    }
  }
  for (auto it = edit_.captures.begin(); it != edit_.captures.end();) {
    const StreamSnap* snap = nullptr;
    for (const auto& item : capture_snapshot_) {
      if (item.index == *it) {
        snap = &item;
        break;
      }
    }
    const PaCapture* live = nullptr;
    for (const auto& capture : state.captures) {
      if (capture.index == *it) {
        live = &capture;
        break;
      }
    }
    if (snap != nullptr && live != nullptr && live->mute == snap->mute &&
        live->channel_volumes == snap->volumes && source_name_for(live->source) == snap->sink) {
      it = edit_.captures.erase(it);
    } else {
      ++it;
    }
  }
  if (!edit_.any()) {
    sound_dirty_ = false;
    clear_sound_journal();
    pending_changed.emit();
  }
}

void SoundPage::touch(SoundField field, std::uint32_t stream) {
  if (freeze_ > 0) {
    return;
  }
  if (!have_snapshot_) {
    take_snapshot();
  }
  switch (field) {
    case SoundField::OutputDevice:
      edit_.output_device = true;
      break;
    case SoundField::OutputPort:
      edit_.output_port = true;
      break;
    case SoundField::OutputVolume:
      edit_.output_volume = true;
      break;
    case SoundField::OutputMute:
      edit_.output_mute = true;
      break;
    case SoundField::InputDevice:
      edit_.input_device = true;
      break;
    case SoundField::InputPort:
      edit_.input_port = true;
      break;
    case SoundField::InputVolume:
      edit_.input_volume = true;
      break;
    case SoundField::InputMute:
      edit_.input_mute = true;
      break;
    case SoundField::Profile:
      edit_.profile = true;
      break;
    case SoundField::Stream:
      edit_.streams.insert(stream);
      break;
    case SoundField::Capture:
      edit_.captures.insert(stream);
      break;
  }
  if (!sound_dirty_) {
    sound_dirty_ = true;
    pending_changed.emit();
  }
  save_sound_journal();
}

std::string SoundPage::combo_key(const std::vector<std::pair<std::string, std::string>>& rows) {
  std::string key;
  for (const auto& row : rows) {
    key += row.first;
    key += '\t';
    key += row.second;
    key += '\n';
  }
  return key;
}

void SoundPage::take_snapshot() {
  const PulseState& state = pulse_.state();
  if (!state.ready) {
    return;
  }
  output_snapshot_ = {};
  input_snapshot_ = {};
  output_snapshot_.name = state.default_sink;
  input_snapshot_.name = state.default_source;
  const PaDevice* sink = nullptr;
  for (const auto& device : state.sinks) {
    if (device.name == state.default_sink) {
      sink = &device;
      break;
    }
  }
  if (sink != nullptr) {
    output_snapshot_.volumes = sink->channel_volumes;
    output_snapshot_.mute = sink->mute;
    output_snapshot_.port = sink->active_port;
  }
  const PaDevice* source = nullptr;
  for (const auto& device : state.sources) {
    if (device.name == state.default_source) {
      source = &device;
      break;
    }
  }
  if (source != nullptr) {
    input_snapshot_.volumes = source->channel_volumes;
    input_snapshot_.mute = source->mute;
    input_snapshot_.port = source->active_port;
  }
  profile_snapshot_.clear();
  profile_card_ = 0;
  have_profile_card_ = false;
  const PaDevice* owner = sink != nullptr ? sink : source;
  if (owner != nullptr) {
    if (const PaCard* card = card_for(owner->card)) {
      profile_card_ = card->index;
      profile_card_name_ = card->name;
      have_profile_card_ = true;
      profile_snapshot_ = card->active_profile;
    }
  }
  stream_snapshot_.clear();
  for (const auto& input : state.inputs) {
    StreamSnap snap;
    snap.application = input.application;
    snap.media_name = input.name;
    snap.sink = sink_name_for(input.sink);
    snap.index = input.index;
    snap.volumes = input.channel_volumes;
    snap.mute = input.mute;
    stream_snapshot_.push_back(std::move(snap));
  }
  capture_snapshot_.clear();
  for (const auto& capture : state.captures) {
    StreamSnap snap;
    snap.application = capture.application;
    snap.media_name = capture.name;
    snap.sink = source_name_for(capture.source);
    snap.index = capture.index;
    snap.volumes = capture.channel_volumes;
    snap.mute = capture.mute;
    capture_snapshot_.push_back(std::move(snap));
  }
  have_snapshot_ = true;
}

std::string SoundPage::source_name_for(std::uint32_t index) const {
  for (const auto& device : pulse_.state().sources) {
    if (device.index == index) {
      return device.name;
    }
  }
  return {};
}

// Mono devices have no balance, so the row hides rather than showing a
// slider that does nothing.
void SoundPage::sync_balance(Gtk::Scale& scale, Gtk::Label* label, const PaDevice* device, bool dragging) {
  const bool show = device != nullptr && can_balance(device->channel_positions);
  scale.set_visible(show);
  scale.set_sensitive(show);
  if (label != nullptr) {
    label->set_visible(show);
  }
  if (show && !dragging) {
    scale.set_value(std::lround(channel_balance(device->channel_volumes, device->channel_positions) * 100.0));
  }
}

std::string SoundPage::sink_name_for(std::uint32_t index) const {
  for (const auto& device : pulse_.state().sinks) {
    if (device.index == index) {
      return device.name;
    }
  }
  return {};
}

bool SoundPage::discard_pending() {
  if (!sound_dirty_) {
    return false;
  }
  revert_page();
  return true;
}

std::string SoundPage::pending_detail() const {
  if (!sound_dirty_) {
    return {};
  }
  const bool levels = edit_.output_volume || edit_.input_volume || edit_.output_mute ||
                      edit_.input_mute || !edit_.streams.empty() || !edit_.captures.empty();
  const bool route = edit_.output_device || edit_.input_device || edit_.output_port ||
                     edit_.input_port || edit_.profile;
  if (edit_.profile && !levels) {
    return "The sound profile has not been kept.";
  }
  if (levels && !route) {
    return "Sound levels have not been kept.";
  }
  return "Sound changes have not been kept.";
}

int SoundPage::output_volume_percent() const {
  if (const PaDevice* sink = selected_sink()) {
    return sink->volume_percent;
  }
  return static_cast<int>(output_volume_.get_value());
}

void SoundPage::set_output_volume_percent(int percent) {
  if (!have_snapshot_) {
    take_snapshot();
  }
  const int clamped = std::max(0, std::min(150, percent));
  output_volume_.set_value(clamped);
}

bool SoundPage::output_muted() const { return output_mute_.get_active(); }

void SoundPage::set_output_muted(bool muted) {
  if (output_mute_.get_active() == muted) {
    return;
  }
  output_mute_.set_active(muted);
}

bool SoundPage::output_ready() const {
  return pulse_.state().ready && selected_sink() != nullptr;
}

bool SoundPage::commit_pending() {
  // The next edit snapshots the levels as they are then, including changes
  // made by volume keys after this Apply.
  edit_ = {};
  have_snapshot_ = false;
  clear_sound_journal();
  if (sound_dirty_) {
    sound_dirty_ = false;
    pending_changed.emit();
  }
  return true;
}

void SoundPage::revert_page() {
  if (!sound_dirty_ || !have_snapshot_) {
    return;
  }
  if (edit_.output_device && !output_snapshot_.name.empty()) {
    pulse_.set_default_sink(output_snapshot_.name);
  }
  if (edit_.input_device && !input_snapshot_.name.empty()) {
    pulse_.set_default_source(input_snapshot_.name);
  }
  const PaDevice* sink = nullptr;
  for (const auto& device : pulse_.state().sinks) {
    if (device.name == output_snapshot_.name) {
      sink = &device;
      break;
    }
  }
  if (sink != nullptr) {
    if (edit_.output_volume && !output_snapshot_.volumes.empty()) {
      pulse_.set_sink_volumes(sink->index, output_snapshot_.volumes);
    }
    if (edit_.output_mute) {
      pulse_.set_sink_mute(sink->index, output_snapshot_.mute);
    }
    if (edit_.output_port && !output_snapshot_.port.empty()) {
      pulse_.set_sink_port(sink->index, output_snapshot_.port);
    }
  }
  const PaDevice* source = nullptr;
  for (const auto& device : pulse_.state().sources) {
    if (device.name == input_snapshot_.name) {
      source = &device;
      break;
    }
  }
  if (source != nullptr) {
    if (edit_.input_volume && !input_snapshot_.volumes.empty()) {
      pulse_.set_source_volumes(source->index, input_snapshot_.volumes);
    }
    if (edit_.input_mute) {
      pulse_.set_source_mute(source->index, input_snapshot_.mute);
    }
    if (edit_.input_port && !input_snapshot_.port.empty()) {
      pulse_.set_source_port(source->index, input_snapshot_.port);
    }
  }
  if (edit_.profile && have_profile_card_ && !profile_snapshot_.empty()) {
    pulse_.set_card_profile(profile_card_, profile_snapshot_);
  }
  std::vector<bool> used(pulse_.state().inputs.size(), false);
  for (const auto& snap : stream_snapshot_) {
    const PaInput* match = nullptr;
    for (std::size_t i = 0; i < pulse_.state().inputs.size(); ++i) {
      const auto& input = pulse_.state().inputs[i];
      if (used[i]) {
        continue;
      }
      if (input.index == snap.index && input.application == snap.application) {
        match = &input;
        used[i] = true;
        break;
      }
    }
    if (match == nullptr) {
      for (std::size_t i = 0; i < pulse_.state().inputs.size(); ++i) {
        const auto& input = pulse_.state().inputs[i];
        if (used[i]) {
          continue;
        }
        if (input.application == snap.application && input.name == snap.media_name) {
          match = &input;
          used[i] = true;
          break;
        }
      }
    }
    if (match == nullptr || edit_.streams.count(snap.index) == 0) {
      continue;
    }
    if (!snap.volumes.empty()) {
      pulse_.set_input_volumes(match->index, snap.volumes);
    }
    pulse_.set_input_mute(match->index, snap.mute);
    if (!snap.sink.empty()) {
      pulse_.move_input_to_sink(match->index, snap.sink);
    }
  }
  std::vector<bool> capture_used(pulse_.state().captures.size(), false);
  for (const auto& snap : capture_snapshot_) {
    const PaCapture* match = nullptr;
    for (std::size_t i = 0; i < pulse_.state().captures.size(); ++i) {
      const auto& capture = pulse_.state().captures[i];
      if (capture_used[i] || edit_.captures.count(snap.index) == 0) {
        continue;
      }
      if (capture.index == snap.index ||
          (capture.application == snap.application && capture.name == snap.media_name)) {
        match = &capture;
        capture_used[i] = true;
        break;
      }
    }
    if (match == nullptr) {
      continue;
    }
    if (!snap.volumes.empty()) {
      pulse_.set_capture_volumes(match->index, snap.volumes);
    }
    pulse_.set_capture_mute(match->index, snap.mute);
    if (!snap.sink.empty()) {
      pulse_.move_capture_to_source(match->index, snap.sink);
    }
  }
  edit_ = {};
  have_snapshot_ = false;
  sound_dirty_ = false;
  clear_sound_journal();
  pending_changed.emit();
}

const PaDevice* SoundPage::selected_sink() const {
  const std::string name = output_.get_active_id();
  for (const auto& device : pulse_.state().sinks) {
    if (device.name == name) {
      return &device;
    }
  }
  return pulse_.state().sinks.empty() ? nullptr : &pulse_.state().sinks.front();
}

const PaDevice* SoundPage::selected_source() const {
  const std::string name = input_.get_active_id();
  for (const auto& device : pulse_.state().sources) {
    if (device.name == name) {
      return &device;
    }
  }
  return pulse_.state().sources.empty() ? nullptr : &pulse_.state().sources.front();
}

const PaCard* SoundPage::card_for(std::uint32_t index) const {
  for (const auto& card : pulse_.state().cards) {
    if (card.index == index) {
      return &card;
    }
  }
  return nullptr;
}

SoundPage::~SoundPage() {
  pulse_changed_.disconnect();
  pulse_peak_.disconnect();
  pulse_.set_peak_source("");
  if (sound_dirty_) {
    revert_page();
  }
}

std::string SoundPage::sound_journal_path() {
  const char* dir = g_get_user_config_dir();
  const std::string root = dir != nullptr && dir[0] != '\0' ? dir : "/tmp";
  return root + "/lcos-settings/sound.rollback";
}

void SoundPage::clear_sound_journal() { ::unlink(sound_journal_path().c_str()); }

void SoundPage::save_sound_journal() const {
  if (!have_snapshot_ || !edit_.any()) {
    clear_sound_journal();
    return;
  }
  SoundRollback rollback;
  rollback.output_device = edit_.output_device;
  rollback.output_name = output_snapshot_.name;
  rollback.output_volume = edit_.output_volume;
  rollback.output_volumes = output_snapshot_.volumes;
  rollback.output_mute_set = edit_.output_mute;
  rollback.output_mute = output_snapshot_.mute;
  rollback.output_port = edit_.output_port;
  rollback.output_port_name = output_snapshot_.port;
  rollback.input_device = edit_.input_device;
  rollback.input_name = input_snapshot_.name;
  rollback.input_volume = edit_.input_volume;
  rollback.input_volumes = input_snapshot_.volumes;
  rollback.input_mute_set = edit_.input_mute;
  rollback.input_mute = input_snapshot_.mute;
  rollback.input_port = edit_.input_port;
  rollback.input_port_name = input_snapshot_.port;
  rollback.profile = edit_.profile && have_profile_card_;
  rollback.profile_card = profile_card_name_;
  rollback.profile_name = profile_snapshot_;
  for (const auto& snap : stream_snapshot_) {
    if (edit_.streams.count(snap.index) == 0) {
      continue;
    }
    SoundRollbackStream stream;
    stream.application = snap.application;
    stream.media = snap.media_name;
    stream.mute = snap.mute;
    stream.volumes = snap.volumes;
    stream.sink = snap.sink;
    rollback.streams.push_back(std::move(stream));
  }
  for (const auto& snap : capture_snapshot_) {
    if (edit_.captures.count(snap.index) == 0) {
      continue;
    }
    SoundRollbackStream stream;
    stream.application = snap.application;
    stream.media = snap.media_name;
    stream.mute = snap.mute;
    stream.volumes = snap.volumes;
    stream.sink = snap.sink;
    rollback.captures.push_back(std::move(stream));
  }
  const std::string path = sound_journal_path();
  const auto slash = path.find_last_of('/');
  if (slash != std::string::npos) {
    g_mkdir_with_parents(path.substr(0, slash).c_str(), 0700);
  }
  ReplaceRequest request;
  request.mode_if_new = 0600;
  std::string error;
  replace_regular_file(path, format_sound_rollback(rollback), request, &error);
}

void SoundPage::restore_sound_journal() {
  if (journal_checked_ || !pulse_.state().ready) {
    return;
  }
  journal_checked_ = true;
  const std::string path = sound_journal_path();
  std::ifstream in(path);
  if (!in) {
    return;
  }
  const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  in.close();
  SoundRollback rollback;
  std::string error;
  if (!parse_sound_rollback(text, rollback, &error) || !rollback.any()) {
    clear_sound_journal();
    return;
  }
  if (rollback.output_device && !rollback.output_name.empty()) {
    pulse_.set_default_sink(rollback.output_name);
  }
  if (rollback.input_device && !rollback.input_name.empty()) {
    pulse_.set_default_source(rollback.input_name);
  }
  for (const auto& device : pulse_.state().sinks) {
    if (device.name != rollback.output_name) {
      continue;
    }
    if (rollback.output_volume && !rollback.output_volumes.empty()) {
      pulse_.set_sink_volumes(device.index, rollback.output_volumes);
    }
    if (rollback.output_mute_set) {
      pulse_.set_sink_mute(device.index, rollback.output_mute);
    }
    if (rollback.output_port && !rollback.output_port_name.empty()) {
      pulse_.set_sink_port(device.index, rollback.output_port_name);
    }
    break;
  }
  for (const auto& device : pulse_.state().sources) {
    if (device.name != rollback.input_name) {
      continue;
    }
    if (rollback.input_volume && !rollback.input_volumes.empty()) {
      pulse_.set_source_volumes(device.index, rollback.input_volumes);
    }
    if (rollback.input_mute_set) {
      pulse_.set_source_mute(device.index, rollback.input_mute);
    }
    if (rollback.input_port && !rollback.input_port_name.empty()) {
      pulse_.set_source_port(device.index, rollback.input_port_name);
    }
    break;
  }
  if (rollback.profile && !rollback.profile_name.empty()) {
    for (const auto& card : pulse_.state().cards) {
      if (card.name == rollback.profile_card) {
        pulse_.set_card_profile(card.index, rollback.profile_name);
        break;
      }
    }
  }
  std::vector<bool> used(pulse_.state().inputs.size(), false);
  for (const auto& stream : rollback.streams) {
    for (std::size_t i = 0; i < pulse_.state().inputs.size(); ++i) {
      const auto& input = pulse_.state().inputs[i];
      if (used[i] || input.application != stream.application || input.name != stream.media) {
        continue;
      }
      used[i] = true;
      if (!stream.volumes.empty()) {
        pulse_.set_input_volumes(input.index, stream.volumes);
      }
      pulse_.set_input_mute(input.index, stream.mute);
      if (!stream.sink.empty()) {
        pulse_.move_input_to_sink(input.index, stream.sink);
      }
      break;
    }
  }
  std::vector<bool> capture_used(pulse_.state().captures.size(), false);
  for (const auto& stream : rollback.captures) {
    for (std::size_t i = 0; i < pulse_.state().captures.size(); ++i) {
      const auto& capture = pulse_.state().captures[i];
      if (capture_used[i] || capture.application != stream.application || capture.name != stream.media) {
        continue;
      }
      capture_used[i] = true;
      if (!stream.volumes.empty()) {
        pulse_.set_capture_volumes(capture.index, stream.volumes);
      }
      pulse_.set_capture_mute(capture.index, stream.mute);
      if (!stream.sink.empty()) {
        pulse_.move_capture_to_source(capture.index, stream.sink);
      }
      break;
    }
  }
  clear_sound_journal();
}

void SoundPage::refresh() {
  restore_sound_journal();
  const PulseState& state = pulse_.state();
  if (!state.ready && settings_sample()) {
    show_sample();
    return;
  }
  Freeze freeze(freeze_);
  if (!state.ready) {
    status_->set_text(kPulseOutput);
    if (auto* banner = status_->get_parent()) {
      banner->show();
    }
    set_output_controls_sensitive(false);
  } else {
    status_->set_text("");
    if (auto* banner = status_->get_parent()) {
      banner->hide();
    }
    set_output_controls_sensitive(!state.sinks.empty());
  }

  std::vector<std::pair<std::string, std::string>> sink_rows;
  for (const auto& device : state.sinks) {
    sink_rows.emplace_back(device.name, device.description);
  }
  // An empty sink list must not match the initial empty cache, or the
  // combo stays a blank arrow instead of "No output device".
  const std::string sink_key =
      sink_rows.empty() ? std::string("no-output") : combo_key(sink_rows);
  if (sink_key != output_rows_) {
    output_rows_ = sink_key;
    const std::string previous_out = output_.get_active_id();
    output_.remove_all();
    for (const auto& row : sink_rows) {
      output_.append(row.first, row.second);
    }
    if (sink_rows.empty()) {
      output_.append("", _("No output device"));
      output_.set_active(0);
    }
    const bool default_listed =
        std::any_of(sink_rows.begin(), sink_rows.end(), [&](const auto& row) {
          return row.first == state.default_sink;
        });
    if (!state.default_sink.empty() && default_listed) {
      output_.set_active_id(state.default_sink);
    } else if (!previous_out.empty()) {
      output_.set_active_id(previous_out);
    }
    if (output_.get_active_id().empty() && !state.sinks.empty()) {
      output_.set_active(0);
    }
    if (sink_rows.empty()) {
      output_.set_active(0);
    }
  }

  std::vector<std::pair<std::string, std::string>> source_rows;
  for (const auto& device : state.sources) {
    source_rows.emplace_back(device.name, device.description);
  }
  // An empty source list must not match the initial empty cache, or the
  // combo stays a blank arrow instead of "No input device".
  const std::string source_key =
      source_rows.empty() ? std::string("no-input") : combo_key(source_rows);
  if (source_key != input_rows_) {
    input_rows_ = source_key;
    const std::string previous_in = input_.get_active_id();
    input_.remove_all();
    for (const auto& row : source_rows) {
      input_.append(row.first, row.second);
    }
    if (source_rows.empty()) {
      // TEST-PASS L12: say so instead of a blank menu (only a monitor of
      // an output, or nothing, is present).
      input_.append("", _("No input device"));
      input_.set_active(0);
    }
    const bool default_listed =
        std::any_of(source_rows.begin(), source_rows.end(), [&](const auto& row) {
          return row.first == state.default_source;
        });
    if (!state.default_source.empty() && default_listed) {
      input_.set_active_id(state.default_source);
    } else if (!previous_in.empty()) {
      input_.set_active_id(previous_in);
    }
    if (input_.get_active_id().empty() && !source_rows.empty()) {
      input_.set_active(0);
    }
    if (source_rows.empty()) {
      input_.set_active(0);
    }
  }

  auto fill_ports = [](Gtk::ComboBoxText& combo, const PaDevice* device, std::string& cache) {
    std::vector<std::pair<std::string, std::string>> rows;
    if (device != nullptr) {
      for (const auto& port : device->ports) {
        rows.emplace_back(port.name, port.description);
      }
    }
    const std::string key = combo_key(rows);
    if (key == cache && device != nullptr) {
      if (!device->active_port.empty() && combo.get_active_id() != device->active_port) {
        combo.set_active_id(device->active_port);
      }
      return;
    }
    cache = key;
    const std::string previous = combo.get_active_id();
    combo.remove_all();
    if (device == nullptr) {
      combo.set_sensitive(false);
      combo.set_visible(false);
      return;
    }
    for (const auto& port : device->ports) {
      combo.append(port.name, port.description);
    }
    const bool show = !device->ports.empty();
    combo.set_visible(show);
    combo.set_sensitive(show);
    if (!device->active_port.empty()) {
      combo.set_active_id(device->active_port);
    } else if (!previous.empty()) {
      combo.set_active_id(previous);
    }
  };
  const PaDevice* sink = selected_sink();
  const PaDevice* source = selected_source();
  fill_ports(output_port_, sink, output_port_rows_);
  fill_ports(input_port_, source, input_port_rows_);
  if (output_port_label_ != nullptr) {
    output_port_label_->set_visible(output_port_.get_visible());
  }
  if (input_port_label_ != nullptr) {
    input_port_label_->set_visible(input_port_.get_visible());
  }
  if (sink != nullptr) {
    if (!output_dragging_) {
      output_volume_.set_value(sink->volume_percent);
    }
    output_mute_.set_active(sink->mute);
  }
  if (source != nullptr) {
    if (!input_dragging_) {
      input_volume_.set_value(source->volume_percent);
    }
    input_mute_.set_active(source->mute);
  }
  sync_balance(output_balance_, output_balance_label_, state.ready ? sink : nullptr, output_balance_dragging_);
  sync_balance(input_balance_, input_balance_label_, state.ready ? source : nullptr, input_balance_dragging_);

  const PaDevice* owner = sink != nullptr ? sink : source;
  const PaCard* card = nullptr;
  if (owner != nullptr) {
    card = card_for(owner->card);
  }
  if (card == nullptr) {
    for (const auto& item : state.cards) {
      if (!item.profiles.empty()) {
        card = &item;
        break;
      }
    }
  }
  std::vector<std::pair<std::string, std::string>> profile_rows;
  std::string active_profile;
  if (card != nullptr) {
    active_profile = card->active_profile;
    for (const auto& item : card->profiles) {
      profile_rows.emplace_back(item.first, item.second);
    }
  }
  const std::string profile_key = combo_key(profile_rows);
  if (profile_key != profile_rows_) {
    profile_rows_ = profile_key;
    profile_.remove_all();
    for (const auto& row : profile_rows) {
      profile_.append(row.first, row.second);
    }
    profile_.set_sensitive(!profile_rows.empty());
  }
  if (!active_profile.empty() && profile_.get_active_id() != active_profile) {
    profile_.set_active_id(active_profile);
  }
  const bool show_profile = !profile_rows.empty();
  profile_.set_visible(show_profile);
  if (profile_label_ != nullptr) {
    profile_label_->set_visible(show_profile);
  }
  if (card_group_ != nullptr) {
    if (show_profile) {
      show_card_group(*card_group_);
    } else {
      card_group_->hide();
    }
  }
  const bool pulse_up = state.ready && state.error.empty();
  const bool have_input = pulse_up && !state.sources.empty();
  input_.set_sensitive(have_input);
  input_volume_.set_sensitive(have_input);
  input_mute_.set_sensitive(have_input);
  if (!have_input) {
    input_port_.set_sensitive(false);
  }
  if (input_note_ != nullptr) {
    if (have_input) {
      input_note_->hide();
    } else {
      input_note_->set_text(pulse_up ? "No input device is connected." : kPulseInput);
      input_note_->show();
    }
  }
  // The microphone is opened for the level meter only while the Sound
  // page is on screen (CODE-REVIEW #11).
  const std::string peak_name = source != nullptr ? source->name : std::string();
  // Also reopened when PulseAudio comes back, or when the page was shown
  // before it was ready.
  if (peak_name != peak_source_ || (meter_on_ && !peak_name.empty() && !pulse_.peak_stream_open())) {
    peak_source_ = peak_name;
    if (meter_on_) {
      pulse_.set_peak_source(peak_name);
    }
  }
  if (peak_name.empty() && meter_value_ != nullptr) {
    meter_percent_ = 0;
    input_meter_.set_value(0);
    meter_value_->set_text("0%");
  }
  update_apps();
  update_captures();
  reconcile_edit();
}

void SoundPage::update_apps() {
  const auto& inputs = pulse_.state().inputs;
  std::map<std::uint32_t, const PaInput*> live;
  for (const auto& input : inputs) {
    live[input.index] = &input;
  }
  std::vector<std::uint32_t> gone;
  for (auto& entry : app_rows_) {
    if (live.count(entry.first) == 0 && !entry.second.dragging) {
      gone.push_back(entry.first);
    }
  }
  for (const std::uint32_t index : gone) {
    auto found = app_rows_.find(index);
    if (found == app_rows_.end()) {
      continue;
    }
    apps_->remove(*found->second.row);
    app_rows_.erase(found);
  }
  if (inputs.empty() && app_rows_.empty()) {
    const char* text = pulse_.state().ready ? "No applications are playing audio." : kPulsePlayback;
    if (apps_->get_children().empty()) {
      apps_->pack_start(*make_label(text), Gtk::PACK_SHRINK);
      apps_->show_all();
    } else if (apps_->get_children().size() == 1) {
      if (auto* label = dynamic_cast<Gtk::Label*>(apps_->get_children().front())) {
        label->set_text(text);
      }
    }
    return;
  }
  for (auto* child : apps_->get_children()) {
    bool keep = false;
    for (const auto& entry : app_rows_) {
      if (entry.second.row == child) {
        keep = true;
      }
    }
    if (!keep) {
      apps_->remove(*child);
    }
  }
  for (const auto& input : inputs) {
    auto found = app_rows_.find(input.index);
    if (found == app_rows_.end()) {
      AppRow row;
      row.scale = Gtk::manage(new Gtk::Scale(Gtk::ORIENTATION_HORIZONTAL));
      row.scale->set_range(0, 150);
      row.scale->set_digits(0);
      row.scale->set_value(input.volume_percent);
      set_accessible_name(*row.scale, input.application.empty() ? "Application volume"
                                                                : input.application + " volume");
      row.mute = make_mute(input.application.empty() ? "Mute application" : "Mute " + input.application);
      row.mute->set_active(input.mute);
      row.device = Gtk::manage(new Gtk::ComboBoxText());
      cap_combo_width(*row.device);
      row.row = make_stream_row(stream_tail_, stream_names_, input.application, *row.scale, row.device,
                               *row.mute);
      const std::uint32_t index = input.index;
      row.scale->signal_value_changed().connect([this, index] {
        if (freeze_ > 0) {
          return;
        }
        auto row_at = app_rows_.find(index);
        if (row_at == app_rows_.end()) {
          return;
        }
        touch(SoundField::Stream, index);
        pulse_.set_input_volume(index, static_cast<int>(row_at->second.scale->get_value()));
      });
      row.mute->signal_toggled().connect([this, index] {
        if (freeze_ > 0) {
          return;
        }
        auto row_at = app_rows_.find(index);
        if (row_at == app_rows_.end()) {
          return;
        }
        touch(SoundField::Stream, index);
        pulse_.set_input_mute(index, row_at->second.mute->get_active());
      });
      row.device->signal_changed().connect([this, index] {
        if (freeze_ > 0) {
          return;
        }
        auto row_at = app_rows_.find(index);
        if (row_at == app_rows_.end() || row_at->second.device == nullptr ||
            row_at->second.device->get_active_id().empty()) {
          return;
        }
        touch(SoundField::Stream, index);
        pulse_.move_input_to_sink(index, row_at->second.device->get_active_id());
      });
      row.scale->signal_button_press_event().connect([this, index](GdkEventButton*) {
        auto row_at = app_rows_.find(index);
        if (row_at != app_rows_.end()) {
          row_at->second.dragging = true;
        }
        return false;
      });
      row.scale->signal_button_release_event().connect([this, index](GdkEventButton*) {
        auto row_at = app_rows_.find(index);
        if (row_at != app_rows_.end()) {
          row_at->second.dragging = false;
        }
        refresh();
        return false;
      });
      apps_->pack_start(*row.row, Gtk::PACK_SHRINK);
      app_rows_.emplace(index, row);
    } else if (!found->second.dragging) {
      found->second.scale->set_value(input.volume_percent);
      found->second.mute->set_active(input.mute);
    }
    auto live_row = found == app_rows_.end() ? app_rows_.find(input.index) : found;
    AppRow* row = live_row == app_rows_.end() ? nullptr : &live_row->second;
    if (row->device != nullptr) {
      std::string key;
      for (const auto& device : pulse_.state().sinks) {
        key += device.name;
        key.push_back('\n');
      }
      if (key != row->device->get_name()) {
        row->device->remove_all();
        for (const auto& device : pulse_.state().sinks) {
          row->device->append(device.name, device.description);
        }
        row->device->set_name(key);
      }
      const std::string sink = sink_name_for(input.sink);
      if (!sink.empty() && row->device->get_active_id() != sink) {
        row->device->set_active_id(sink);
      }
    }
  }
  apps_->show_all();
}

void SoundPage::update_captures() {
  const auto& captures = pulse_.state().captures;
  std::map<std::uint32_t, const PaCapture*> live;
  for (const auto& capture : captures) {
    live[capture.index] = &capture;
  }
  std::vector<std::uint32_t> gone;
  for (const auto& entry : capture_rows_) {
    if (live.count(entry.first) == 0 && !entry.second.dragging) {
      gone.push_back(entry.first);
    }
  }
  for (const std::uint32_t index : gone) {
    auto found = capture_rows_.find(index);
    if (found == capture_rows_.end()) {
      continue;
    }
    recording_->remove(*found->second.row);
    capture_rows_.erase(found);
  }
  // The note follows PulseAudio's state on every refresh. It used to be
  // written once, so a page built before PulseAudio answered (Sound as the
  // first page) said "not running" for good (TEST-PASS M1).
  const char* recording_text =
      pulse_.state().ready && pulse_.state().error.empty() ? "No application is recording." : kPulseRecording;
  if (captures.empty() && capture_rows_.empty()) {
    if (recording_->get_children().empty()) {
      recording_->pack_start(*make_label(recording_text), Gtk::PACK_SHRINK);
      recording_->show_all();
    } else if (recording_->get_children().size() == 1) {
      if (auto* label = dynamic_cast<Gtk::Label*>(recording_->get_children().front())) {
        if (label->get_text() != recording_text) {
          label->set_text(recording_text);
        }
      }
    }
    return;
  }
  for (auto* child : recording_->get_children()) {
    bool keep = false;
    for (const auto& entry : capture_rows_) {
      if (entry.second.row == child) {
        keep = true;
      }
    }
    if (!keep) {
      recording_->remove(*child);
    }
  }
  for (const auto& capture : captures) {
    auto found = capture_rows_.find(capture.index);
    if (found == capture_rows_.end()) {
      AppRow row;
      row.scale = Gtk::manage(new Gtk::Scale(Gtk::ORIENTATION_HORIZONTAL));
      row.scale->set_range(0, 150);
      row.scale->set_digits(0);
      row.scale->set_value(capture.volume_percent);
      set_accessible_name(*row.scale, capture.application.empty() ? "Recording volume"
                                                                  : capture.application + " volume");
      row.mute = make_mute(capture.application.empty() ? "Mute recording" : "Mute " + capture.application);
      row.mute->set_active(capture.mute);
      row.device = Gtk::manage(new Gtk::ComboBoxText());
      cap_combo_width(*row.device);
      set_accessible_name(*row.device, capture.application.empty() ? "Recording input"
                                                                   : capture.application + " input");
      row.row = make_stream_row(stream_tail_, stream_names_, capture.application, *row.scale, row.device,
                               *row.mute);
      const std::uint32_t index = capture.index;
      row.device->signal_changed().connect([this, index] {
        if (freeze_ > 0) {
          return;
        }
        auto row_at = capture_rows_.find(index);
        if (row_at == capture_rows_.end() || row_at->second.device == nullptr ||
            row_at->second.device->get_active_id().empty()) {
          return;
        }
        const std::string wanted = row_at->second.device->get_active_id();
        for (const auto& stream : pulse_.state().captures) {
          if (stream.index == index && source_name_for(stream.source) == wanted) {
            return;
          }
        }
        touch(SoundField::Capture, index);
        pulse_.move_capture_to_source(index, wanted);
      });
      row.scale->signal_value_changed().connect([this, index] {
        if (freeze_ > 0) {
          return;
        }
        auto row_at = capture_rows_.find(index);
        if (row_at == capture_rows_.end()) {
          return;
        }
        touch(SoundField::Capture, index);
        pulse_.set_capture_volume(index, static_cast<int>(row_at->second.scale->get_value()));
      });
      row.mute->signal_toggled().connect([this, index] {
        if (freeze_ > 0) {
          return;
        }
        auto row_at = capture_rows_.find(index);
        if (row_at == capture_rows_.end()) {
          return;
        }
        touch(SoundField::Capture, index);
        pulse_.set_capture_mute(index, row_at->second.mute->get_active());
      });
      row.scale->signal_button_press_event().connect([this, index](GdkEventButton*) {
        auto row_at = capture_rows_.find(index);
        if (row_at != capture_rows_.end()) {
          row_at->second.dragging = true;
        }
        return false;
      });
      row.scale->signal_button_release_event().connect([this, index](GdkEventButton*) {
        auto row_at = capture_rows_.find(index);
        if (row_at != capture_rows_.end()) {
          row_at->second.dragging = false;
        }
        refresh();
        return false;
      });
      recording_->pack_start(*row.row, Gtk::PACK_SHRINK);
      capture_rows_.emplace(index, row);
    } else if (!found->second.dragging) {
      found->second.scale->set_value(capture.volume_percent);
      found->second.mute->set_active(capture.mute);
    }
    auto live_row = capture_rows_.find(capture.index);
    if (live_row != capture_rows_.end() && live_row->second.device != nullptr) {
      Gtk::ComboBoxText* device = live_row->second.device;
      std::string key;
      for (const auto& source : pulse_.state().sources) {
        key += source.name;
        key.push_back('\n');
      }
      if (key != device->get_name()) {
        device->remove_all();
        for (const auto& source : pulse_.state().sources) {
          device->append(source.name, source.description);
        }
        device->set_name(key);
      }
      const std::string source = source_name_for(capture.source);
      if (!source.empty() && device->get_active_id() != source) {
        device->set_active_id(source);
      }
    }
  }
  recording_->show_all();
}

void SoundPage::show_sample() {
  Freeze freeze(freeze_);
  status_->set_text("");
  if (auto* banner = status_->get_parent()) {
    banner->hide();
  }
  output_.remove_all();
  output_.append("alsa_output.built_in", _("Built-in Audio"));
  output_.append("alsa_output.headset", _("USB Headset"));
  output_.set_active(0);
  input_.remove_all();
  input_.append("alsa_input.built_in", _("Built-in Microphone"));
  input_.set_active(0);
  input_.set_sensitive(true);
  output_port_.remove_all();
  output_port_.append("analog-output-speaker", _("Speakers"));
  output_port_.append("analog-output-headphones", _("Headphones"));
  output_port_.set_active(0);
  output_port_.set_visible(true);
  input_port_.remove_all();
  input_port_.append("analog-input-mic", _("Microphone"));
  input_port_.set_active(0);
  input_port_.set_visible(true);
  if (output_port_label_ != nullptr) {
    output_port_label_->show();
  }
  if (input_port_label_ != nullptr) {
    input_port_label_->show();
  }
  output_volume_.set_value(70);
  input_volume_.set_value(55);
  for (auto* scale : {&output_balance_, &input_balance_}) {
    scale->set_visible(true);
    scale->set_sensitive(true);
  }
  output_balance_.set_value(-20);
  input_balance_.set_value(0);
  if (output_balance_label_ != nullptr) {
    output_balance_label_->show();
  }
  if (input_balance_label_ != nullptr) {
    input_balance_label_->show();
  }
  output_mute_.set_active(false);
  input_mute_.set_active(false);
  input_volume_.set_sensitive(true);
  input_mute_.set_sensitive(true);
  profile_.remove_all();
  profile_.append("output:analog-stereo+input:analog-stereo", _("Analog Stereo Duplex"));
  profile_.set_active(0);
  profile_.show();
  if (profile_label_ != nullptr) {
    profile_label_->show();
  }
  if (card_group_ != nullptr) {
    show_card_group(*card_group_);
  }
  input_meter_.set_value(0.42);
  if (meter_value_ != nullptr) {
    meter_value_->set_text("42%");
  }
  if (input_note_ != nullptr) {
    input_note_->hide();
  }
  for (auto* child : apps_->get_children()) {
    apps_->remove(*child);
  }
  app_rows_.clear();
  const char* apps[][3] = {{"Music", "80", "0"}, {"Web Browser", "35", "1"}};
  for (const auto& app : apps) {
    auto* scale = Gtk::manage(new Gtk::Scale(Gtk::ORIENTATION_HORIZONTAL));
    scale->set_range(0, 150);
    scale->set_digits(0);
    scale->set_value(std::stod(app[1]));
    auto* device = Gtk::manage(new Gtk::ComboBoxText());
    device->append("alsa_output.built_in", _("Built-in Audio"));
    device->append("alsa_output.headset", _("USB Headset"));
    device->set_active(std::stoi(app[2]));
    cap_combo_width(*device);
    auto* mute = make_mute(std::string("Mute ") + app[0]);
    apps_->pack_start(*make_stream_row(stream_tail_, stream_names_, app[0], *scale, device, *mute),
                      Gtk::PACK_SHRINK);
  }
  apps_->show_all();
  for (auto* child : recording_->get_children()) {
    recording_->remove(*child);
  }
  capture_rows_.clear();
  auto* record_scale = Gtk::manage(new Gtk::Scale(Gtk::ORIENTATION_HORIZONTAL));
  record_scale->set_range(0, 150);
  record_scale->set_digits(0);
  record_scale->set_value(60);
  auto* record_mute = make_mute(_("Mute Voice"));
  auto* record_device = Gtk::manage(new Gtk::ComboBoxText());
  record_device->append("alsa_input.built_in", _("Built-in Microphone"));
  record_device->append("alsa_input.headset", _("USB Headset Microphone"));
  record_device->set_active(1);
  cap_combo_width(*record_device);
  recording_->pack_start(
      *make_stream_row(stream_tail_, stream_names_, "Voice", *record_scale, record_device, *record_mute),
      Gtk::PACK_SHRINK);
  recording_->show_all();
}

}  // namespace lcos
