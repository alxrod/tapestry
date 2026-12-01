// SPDX-License-Identifier: BSD-3-Clause
// The bar as an island on XREAL glasses: the parts of the bar strip the dotted ground covers.
// Pure: the reports parsed here come from the omarchy-canvas.island bar widgets (shell/island),
// and glasses_island.cpp draws the result.
#pragma once

#include "canvas_core/layout_types.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <optional>
#include <string>
#include <string_view>

namespace omarchy::canvas::island {

enum class Edge { kStart, kEnd };

// `hyprctl canvas-island <monitor> <start|end> <x|none>`: where one end of the island is, in
// logical pixels from the bar's left edge, or that it is gone (the widget left the bar).
struct Report {
  std::string monitor;
  Edge edge = Edge::kStart;
  std::optional<double> x;
};

inline std::optional<Report> parseReport(std::string_view args) {
  const auto next = [&args]() -> std::string_view {
    const auto start = args.find_first_not_of(" \t");
    if (start == std::string_view::npos) {
      args = {};
      return {};
    }
    args.remove_prefix(start);
    const auto end = std::min(args.find_first_of(" \t"), args.size());
    const auto word = args.substr(0, end);
    args.remove_prefix(end);
    return word;
  };
  Report out;
  const auto monitor = next();
  const auto edge = next();
  const auto value = next();
  if (monitor.empty() || value.empty() || !next().empty()) return std::nullopt;
  out.monitor = std::string(monitor);
  if (edge == "start") {
    out.edge = Edge::kStart;
  } else if (edge == "end") {
    out.edge = Edge::kEnd;
  } else {
    return std::nullopt;
  }
  if (value == "none") return out;
  double x = 0.0;
  const auto [ptr, ec] = std::from_chars(value.data(), value.data() + value.size(), x);
  if (ec != std::errc{} || ptr != value.data() + value.size() || !std::isfinite(x)) return std::nullopt;
  out.x = x;
  return out;
}

// The strip around the island: dotted ground either side, and a cap at each end of the island that
// rounds it off (the ground's color outside a half disc of the strip's height).
struct Cut {
  holodesk::canvas::Bounds left_ground;
  holodesk::canvas::Bounds right_ground;
  holodesk::canvas::Bounds left_cap;
  holodesk::canvas::Bounds right_cap;
};

// `strip` is the bar, monitor-local logical; `start` and `end` the island's outer edges from the
// strip's left. Nothing when the island doesn't fit: the bar is then left as it is.
inline std::optional<Cut> cutStrip(const holodesk::canvas::Bounds& strip, double start, double end) {
  if (!(strip.width > 0.0) || !(strip.height > 0.0)) return std::nullopt;
  if (!std::isfinite(start) || !std::isfinite(end)) return std::nullopt;
  const double s = strip.x + std::clamp(start, 0.0, strip.width);
  const double e = strip.x + std::clamp(end, 0.0, strip.width);
  const double r = strip.height / 2.0;
  if (e - s < 2.0 * r) return std::nullopt;
  Cut out;
  out.left_ground = {strip.x, strip.y, s - strip.x, strip.height};
  out.right_ground = {e, strip.y, strip.right() - e, strip.height};
  out.left_cap = {s, strip.y, r, strip.height};
  out.right_cap = {e - r, strip.y, r, strip.height};
  return out;
}

}  // namespace omarchy::canvas::island
