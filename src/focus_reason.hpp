// SPDX-License-Identifier: MIT
// Whether a Hyprland focus reason is one of a set, for both shapes of eFocusReason: bit flags on
// 0.57 (where CLICK_DOWN and CLICK_UP carry CLICK's bit, so a set naming CLICK takes them too), and
// plain numbers on 0.56, where reasons can only be compared. hypr_compat.hpp's focusReasonIn picks
// the shape; this half has no Hyprland in it, so the tests can run it on stand-in enums.
#pragma once

#include <algorithm>
#include <cstdint>
#include <initializer_list>

namespace omarchy::canvas {

template <class Reason>
constexpr bool focusReasonIn(Reason reason, std::initializer_list<Reason> set, bool bit_flags) noexcept {
  if (!bit_flags) return std::ranges::find(set, reason) != set.end();
  uint64_t mask = 0;
  for (const auto r : set) mask |= static_cast<uint64_t>(r);
  return (static_cast<uint64_t>(reason) & mask) != 0;
}

}  // namespace omarchy::canvas
