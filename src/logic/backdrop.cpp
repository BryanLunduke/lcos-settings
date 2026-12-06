// SPDX-License-Identifier: GPL-3.0-or-later

#include "logic/backdrop.hpp"

#include <cctype>

namespace lcos {

std::string backdrop_property(int screen, const std::string& monitor, int workspace,
                              const std::string& leaf) {
  const std::string path = "/backdrop/screen" + std::to_string(screen) + "/monitor" +
                           monitor + "/workspace" + std::to_string(workspace) + "/" + leaf;
  std::string out;
  out.reserve(path.size());
  for (char character : path) {
    if (character != ' ' && character != '\t') {
      out.push_back(character);
    }
  }
  return out;
}

double preview_monitor_aspect(int width, int height) {
  constexpr double kFourThree = 4.0 / 3.0;
  constexpr double kSixteenNine = 16.0 / 9.0;
  constexpr double kSixteenTen = 16.0 / 10.0;
  if (width <= 0 || height <= 0) {
    return kSixteenTen;
  }
  const double aspect = static_cast<double>(width) / static_cast<double>(height);
  if (aspect + 1e-9 < kFourThree || aspect > kSixteenNine + 1e-9) {
    return kSixteenTen;
  }
  return aspect;
}

bool is_backdrop_image(const std::string& filename) {
  const auto dot = filename.rfind('.');
  if (dot == std::string::npos || dot + 1 >= filename.size()) {
    return false;
  }
  std::string ext = filename.substr(dot + 1);
  for (char& character : ext) {
    character = static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
  }
  return ext == "png" || ext == "jpg" || ext == "jpeg" || ext == "bmp" || ext == "gif" ||
         ext == "webp" || ext == "tif" || ext == "tiff" || ext == "svg";
}

std::string wallpaper_folder_label(const std::string& path, const std::string& home) {
  std::string trimmed = path;
  while (trimmed.size() > 1 && trimmed.back() == '/') {
    trimmed.pop_back();
  }
  const auto slash = trimmed.find_last_of('/');
  const std::string base = slash == std::string::npos ? trimmed : trimmed.substr(slash + 1);
  if (!home.empty() && trimmed.compare(0, home.size(), home) == 0) {
    if (trimmed == home + "/Pictures") {
      return "Pictures";
    }
    if (trimmed.size() > home.size() + 1) {
      return trimmed.substr(home.size() + 1);
    }
  }
  if (trimmed.compare(0, 11, "/usr/share/") == 0 || trimmed.compare(0, 17, "/usr/local/share/") == 0) {
    if (base == "backdrops" || base == "backgrounds" || base == "wallpapers") {
      if (trimmed.find("/xfce4/") != std::string::npos) {
        return "Xfce wallpapers";
      }
      return "System wallpapers";
    }
    const auto parent_slash = slash == std::string::npos ? std::string::npos : trimmed.find_last_of('/', slash - 1);
    const std::string parent = parent_slash == std::string::npos ? "" : trimmed.substr(parent_slash + 1, slash - parent_slash - 1);
    if (parent == "backgrounds" || parent == "backdrops" || parent == "wallpapers") {
      std::string name = base;
      if (name == "lcos") {
        name = "LCOS";
      }
      return name + " wallpapers";
    }
  }
  return base.empty() ? path : base;
}

std::string wallpaper_display_name(const std::string& path) {
  const auto slash = path.find_last_of('/');
  std::string name = slash == std::string::npos ? path : path.substr(slash + 1);
  const auto dot = name.find_last_of('.');
  if (dot != std::string::npos && dot > 0 && name.size() - dot <= 5) {
    name = name.substr(0, dot);
  }
  return name;
}

}  // namespace lcos
