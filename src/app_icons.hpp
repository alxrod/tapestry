// SPDX-License-Identifier: MIT
// A window's app icon file from its window class, found the way a launcher finds it: the desktop
// entry named after the class, else one whose StartupWMClass is the class (both ignoring case),
// then its Icon= in hicolor, the user's data directory first (where Omarchy links its themed app
// icons and installs web apps' icons), then pixmaps. Portable, and never throws: it runs in the
// compositor. render_chrome loads the file.
#pragma once

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace omarchy::canvas::app_icons {

namespace fs = std::filesystem;

inline std::string lower(std::string s) {
  std::ranges::transform(s, s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return s;
}

// Not named exists: argument-dependent lookup would also find std::filesystem::exists.
inline bool present(const fs::path& p) {
  std::error_code ec;
  return fs::exists(p, ec);
}

// XDG data directories, most specific first.
inline std::vector<fs::path> dataDirs() {
  std::vector<fs::path> dirs;
  if (const char* data = std::getenv("XDG_DATA_HOME"); data && *data) dirs.emplace_back(data);
  else if (const char* home = std::getenv("HOME"); home && *home) dirs.emplace_back(fs::path(home) / ".local/share");
  const char* sys = std::getenv("XDG_DATA_DIRS");
  const std::string rest = sys && *sys ? sys : "/usr/local/share:/usr/share";
  for (std::size_t at = 0; at <= rest.size();) {
    const auto colon = std::min(rest.find(':', at), rest.size());
    if (colon > at) dirs.emplace_back(rest.substr(at, colon - at));
    at = colon + 1;
  }
  return dirs;
}

// Every desktop entry's Icon=, by lower-case file name and by lower-case StartupWMClass; the most
// specific data directory wins.
struct Entries {
  std::map<std::string, std::string> by_name, by_wm_class;
};
inline Entries readEntries(const std::vector<fs::path>& dirs) {
  Entries entries;
  for (const auto& dir : dirs) {
    std::error_code ec;
    for (fs::directory_iterator it(dir / "applications", ec), end; !ec && it != end; it.increment(ec)) {
      const fs::path& path = it->path();
      if (path.extension() != ".desktop") continue;
      std::string icon, wm_class, line;
      bool main_group = false;
      std::ifstream in(path);
      while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!line.empty() && line.front() == '[') {
          if (main_group) break;  // the main group comes first; the rest is actions
          main_group = line == "[Desktop Entry]";
        } else if (main_group && line.starts_with("Icon=")) icon = line.substr(5);
        else if (main_group && line.starts_with("StartupWMClass=")) wm_class = line.substr(15);
      }
      if (icon.empty()) continue;
      entries.by_name.try_emplace(lower(path.stem().string()), icon);
      if (!wm_class.empty()) entries.by_wm_class.try_emplace(lower(wm_class), icon);
    }
  }
  return entries;
}

// The Icon= for a window class; empty when no entry has one.
inline std::string iconName(const Entries& entries, const std::string& app_class) {
  const auto want = lower(app_class);
  if (const auto it = entries.by_name.find(want); it != entries.by_name.end()) return it->second;
  if (const auto it = entries.by_wm_class.find(want); it != entries.by_wm_class.end()) return it->second;
  return {};
}

// The file for an Icon= value: an absolute path as it is, else the first in hicolor (scalable SVG
// first, then PNGs at 48, 64, 128, 256, 32), most specific data directory first, else pixmaps. Empty when
// there is none.
inline fs::path iconFile(const std::string& name, const std::vector<fs::path>& dirs) {
  if (name.empty()) return {};
  if (const fs::path path(name); path.is_absolute()) return present(path) ? path : fs::path{};
  static const char* const kSizes[] = {"scalable", "48x48", "64x64", "128x128", "256x256", "32x32"};
  // Legacy entries already carry the extension; only these two count (org.gnome.Nautilus has dots).
  const auto has = [&](std::string_view ext) { return name.size() > ext.size() && name.ends_with(ext); };
  const std::vector<std::string> files = has(".png") || has(".svg")
                                             ? std::vector<std::string>{name}
                                             : std::vector<std::string>{name + ".svg", name + ".png"};
  for (const auto& dir : dirs)
    for (const char* size : kSizes)
      for (const auto& f : files)
        if (const auto file = dir / "icons/hicolor" / size / "apps" / f; present(file)) return file;
  for (const auto& dir : dirs)
    for (const auto& f : files)
      if (const auto file = dir / "pixmaps" / f; present(file)) return file;
  return {};
}

// What a marker shows without an icon: the class's last dotted part's first letter, upper case.
inline std::string initial(const std::string& app_class) {
  const auto dot = app_class.rfind('.');
  const std::string tail = dot == std::string::npos ? app_class : app_class.substr(dot + 1);
  for (unsigned char c : tail)
    if (std::isalnum(c)) return std::string(1, static_cast<char>(std::toupper(c)));
  return {};
}

}  // namespace omarchy::canvas::app_icons
