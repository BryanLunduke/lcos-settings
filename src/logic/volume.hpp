// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef LCOS_LOGIC_VOLUME_HPP
#define LCOS_LOGIC_VOLUME_HPP

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace lcos {

// PA_VOLUME_NORM. Kept here so the conversion can be tested without libpulse.
inline constexpr std::uint32_t kPaVolumeNorm = 65536;
inline constexpr int kVolumePercentMax = 150;

inline int volume_to_percent(std::uint32_t volume) {
  return static_cast<int>(
      std::lround(100.0 * static_cast<double>(volume) / kPaVolumeNorm));
}

inline std::uint32_t percent_to_volume(int percent) {
  percent = std::clamp(percent, 0, kVolumePercentMax);
  return static_cast<std::uint32_t>(
      std::lround(static_cast<double>(percent) / 100.0 * kPaVolumeNorm));
}

// Move every channel so the loudest one matches `percent`, keeping the
// ratio between channels. That is what preserves balance.
inline std::vector<std::uint32_t> scale_channel_volumes(const std::vector<std::uint32_t>& channels,
                                                       int percent) {
  const std::uint32_t target = percent_to_volume(percent);
  if (channels.empty()) {
    return {target};
  }
  std::uint32_t loudest = 0;
  for (const std::uint32_t volume : channels) {
    loudest = std::max(loudest, volume);
  }
  if (loudest == 0) {
    return std::vector<std::uint32_t>(channels.size(), target);
  }
  std::vector<std::uint32_t> scaled;
  scaled.reserve(channels.size());
  for (const std::uint32_t volume : channels) {
    scaled.push_back(static_cast<std::uint32_t>(
        std::lround(static_cast<double>(volume) / static_cast<double>(loudest) * target)));
  }
  return scaled;
}

// pa_channel_position_t values that libpulse treats as left or right when it
// computes balance. pulse_client.cpp checks these against libpulse.
enum class ChannelSide { Left, Right, Neither };

inline ChannelSide channel_side(int position) {
  switch (position) {
    case 1:   // FRONT_LEFT
    case 5:   // REAR_LEFT
    case 8:   // FRONT_LEFT_OF_CENTER
    case 10:  // SIDE_LEFT
    case 45:  // TOP_FRONT_LEFT
    case 48:  // TOP_REAR_LEFT
      return ChannelSide::Left;
    case 2:   // FRONT_RIGHT
    case 6:   // REAR_RIGHT
    case 9:   // FRONT_RIGHT_OF_CENTER
    case 11:  // SIDE_RIGHT
    case 46:  // TOP_FRONT_RIGHT
    case 49:  // TOP_REAR_RIGHT
      return ChannelSide::Right;
    default:
      return ChannelSide::Neither;
  }
}

// Balance needs at least one left and one right channel, like
// pa_channel_map_can_balance.
inline bool can_balance(const std::vector<int>& positions) {
  bool left = false;
  bool right = false;
  for (const int position : positions) {
    left = left || channel_side(position) == ChannelSide::Left;
    right = right || channel_side(position) == ChannelSide::Right;
  }
  return left && right;
}

// -1 is all left, 0 is centred, 1 is all right (pa_cvolume_get_balance).
inline double channel_balance(const std::vector<std::uint32_t>& volumes, const std::vector<int>& positions) {
  if (volumes.size() != positions.size() || !can_balance(positions)) {
    return 0.0;
  }
  double left = 0;
  double right = 0;
  int left_count = 0;
  int right_count = 0;
  for (std::size_t i = 0; i < volumes.size(); ++i) {
    const ChannelSide side = channel_side(positions[i]);
    if (side == ChannelSide::Left) {
      left += volumes[i];
      ++left_count;
    } else if (side == ChannelSide::Right) {
      right += volumes[i];
      ++right_count;
    }
  }
  left /= left_count;
  right /= right_count;
  if (left == right) {
    return 0.0;
  }
  if (right > left) {
    return 1.0 - left / right;
  }
  return right / left - 1.0;
}

// pa_cvolume_set_balance: the louder side keeps the loudest level, the other
// side is scaled down. Centre and LFE channels do not move.
inline std::vector<std::uint32_t> set_channel_balance(const std::vector<std::uint32_t>& volumes,
                                                      const std::vector<int>& positions, double balance) {
  if (volumes.size() != positions.size() || !can_balance(positions)) {
    return volumes;
  }
  balance = std::clamp(balance, -1.0, 1.0);
  double left = 0;
  double right = 0;
  int left_count = 0;
  int right_count = 0;
  for (std::size_t i = 0; i < volumes.size(); ++i) {
    const ChannelSide side = channel_side(positions[i]);
    if (side == ChannelSide::Left) {
      left += volumes[i];
      ++left_count;
    } else if (side == ChannelSide::Right) {
      right += volumes[i];
      ++right_count;
    }
  }
  left /= left_count;
  right /= right_count;
  const double loudest = std::max(left, right);
  double new_left = loudest;
  double new_right = loudest;
  if (balance < 0) {
    new_right = (1.0 + balance) * loudest;
  } else {
    new_left = (1.0 - balance) * loudest;
  }
  std::vector<std::uint32_t> out = volumes;
  for (std::size_t i = 0; i < volumes.size(); ++i) {
    const ChannelSide side = channel_side(positions[i]);
    if (side == ChannelSide::Left) {
      out[i] = left == 0 ? static_cast<std::uint32_t>(std::lround(new_left))
                         : static_cast<std::uint32_t>(std::lround(volumes[i] * new_left / left));
    } else if (side == ChannelSide::Right) {
      out[i] = right == 0 ? static_cast<std::uint32_t>(std::lround(new_right))
                          : static_cast<std::uint32_t>(std::lround(volumes[i] * new_right / right));
    }
  }
  return out;
}

}  // namespace lcos

#endif
