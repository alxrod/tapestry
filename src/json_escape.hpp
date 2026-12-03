// SPDX-License-Identifier: MIT
// A string made safe inside a JSON string literal, for the hyprctl JSON replies: quotes and
// backslashes are escaped, control characters become spaces. Hyprland-free.
#pragma once

#include <string>
#include <string_view>

namespace omarchy::canvas {

inline std::string jsonEscape(std::string_view in) {
  std::string out;
  for (char c : in) {
    if (c == '"' || c == '\\') {
      out += '\\';
      out += c;
    } else if (static_cast<unsigned char>(c) < 0x20) {
      out += ' ';
    } else {
      out += c;
    }
  }
  return out;
}

}  // namespace omarchy::canvas
