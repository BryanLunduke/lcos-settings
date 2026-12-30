// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef LCOS_PULSE_CLIENT_HPP
#define LCOS_PULSE_CLIENT_HPP

#include <sigc++/signal.h>

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace lcos {

struct PaPort {
  std::string name;
  std::string description;
};

struct PaDevice {
  std::uint32_t index = 0;
  std::string name;
  std::string description;
  std::uint32_t card = 0;
  int channels = 2;
  int volume_percent = 0;
  bool mute = false;
  std::vector<std::uint32_t> channel_volumes;
  // pa_channel_position_t per channel, for balance.
  std::vector<int> channel_positions;
  std::string active_port;
  std::vector<PaPort> ports;
};

struct PaInput {
  std::uint32_t index = 0;
  std::uint32_t sink = 0;
  std::string name;
  std::string application;
  int channels = 2;
  int volume_percent = 0;
  bool mute = false;
  std::vector<std::uint32_t> channel_volumes;
};

struct PaCapture {
  std::uint32_t index = 0;
  std::uint32_t source = 0;
  std::string name;
  std::string application;
  int channels = 2;
  int volume_percent = 0;
  bool mute = false;
  std::vector<std::uint32_t> channel_volumes;
};

struct PaCard {
  std::uint32_t index = 0;
  std::string name;
  std::string description;
  std::string active_profile;
  std::vector<std::pair<std::string, std::string>> profiles;
};

struct PulseState {
  bool ready = false;
  std::string error;
  std::string default_sink;
  std::string default_source;
  std::vector<PaDevice> sinks;
  std::vector<PaDevice> sources;
  std::vector<PaInput> inputs;
  std::vector<PaCapture> captures;
  std::vector<PaCard> cards;
};

// PulseAudio client on the glib main loop. LCOS 1.0 uses PulseAudio 17,
// not PipeWire, as the sound server. Volumes are persisted by PulseAudio
// itself (~/.config/pulse), which is what pavucontrol writes.
class PulseClient {
 public:
  PulseClient();
  ~PulseClient();

  PulseClient(const PulseClient&) = delete;
  PulseClient& operator=(const PulseClient&) = delete;

  void connect();
  const PulseState& state() const { return state_; }
  sigc::signal<void> changed;
  // Microphone peak, 0 to 1. Separate from changed so the meter does not rebuild the page.
  sigc::signal<void, float> peak;

  void set_sink_volume(std::uint32_t index, int percent);
  void set_sink_volumes(std::uint32_t index, const std::vector<std::uint32_t>& volumes);
  void set_sink_mute(std::uint32_t index, bool mute);
  void set_sink_port(std::uint32_t index, const std::string& port);
  void set_default_sink(const std::string& name);

  void set_source_volume(std::uint32_t index, int percent);
  void set_source_volumes(std::uint32_t index, const std::vector<std::uint32_t>& volumes);
  void set_source_mute(std::uint32_t index, bool mute);
  void set_source_port(std::uint32_t index, const std::string& port);
  void set_default_source(const std::string& name);

  void set_input_volume(std::uint32_t index, int percent);
  void set_input_volumes(std::uint32_t index, const std::vector<std::uint32_t>& volumes);
  void set_input_mute(std::uint32_t index, bool mute);
  void move_input_to_sink(std::uint32_t index, const std::string& sink_name);
  void set_capture_volume(std::uint32_t index, int percent);
  void set_capture_volumes(std::uint32_t index, const std::vector<std::uint32_t>& volumes);
  void set_capture_mute(std::uint32_t index, bool mute);
  void move_capture_to_source(std::uint32_t index, const std::string& source_name);
  // -1 left to 1 right. Does nothing for a device without left and right channels.
  void set_sink_balance(std::uint32_t index, double balance);
  void set_source_balance(std::uint32_t index, double balance);
  // Opens the microphone level meter on that source, or closes it for "".
  // There is never more than one meter stream.
  void set_peak_source(const std::string& source_name);
  bool peak_stream_open() const;
  // Meter updates per second.
  static constexpr unsigned kPeakRate = 10;
  void set_card_profile(std::uint32_t index, const std::string& profile);

  bool callbacks_ok() const;

  // Used by the callbacks in the implementation file.
  void on_ready();
  void on_failed(const std::string& message);
  void note_server(const std::string& sink, const std::string& source);
  void add_sink(PaDevice device);
  void add_source(PaDevice device);
  void add_input(PaInput input);
  void add_capture(PaCapture capture);
  void add_card(PaCard card);
  void note_peak(float level);
  void list_finished();
  void track_op(void* operation);

 private:
  friend struct SoundProfileTestAccess;

  void refresh();
  void close_peak_stream();
  void prune_ops();
  void cancel_ops();
  const PaDevice* find_sink(std::uint32_t index) const;
  const PaDevice* find_source(std::uint32_t index) const;
  const PaInput* find_input(std::uint32_t index) const;
  const PaCapture* find_capture(std::uint32_t index) const;

  struct Impl;
  Impl* impl_ = nullptr;
  PulseState state_;
  PulseState incoming_;
  int pending_ = 0;
  bool refreshing_ = false;
  bool refresh_again_ = false;
};

}  // namespace lcos

#endif
