#include "canvas_core/layout_types.h"

namespace holodesk::canvas {
const char* ModeName(Mode m) {
  switch (m) {
    case Mode::kMap:
      return "Map";
    case Mode::kFocus:
      return "Focus";
    case Mode::kMultitask:
      return "Multitask";
  }
  return "Map";
}
const char* SurfaceName(SurfaceMode m) {
  switch (m) {
    case SurfaceMode::kLive:
      return "live";
    case SurfaceMode::kHidden:
      return "hidden";
    case SurfaceMode::kRetainPending:
      return "retain-pending";
    case SurfaceMode::kFrozen:
      return "frozen";
    case SurfaceMode::kResumePending:
      return "resume-pending";
    case SurfaceMode::kUnavailable:
      return "unavailable";
  }
  return "unavailable";
}
double MapScale(Bounds v) { return v.height > 0 ? v.height / kBandHeight : 0; }
double MapCardInset(Bounds world, Bounds viewport, const Policy& policy,
                    std::size_t stack_count) {
  const double scale = MapScale(viewport);
  // A standard world-space gap plus two existing insets is the old visible
  // gap. Add that same amount again, shared between the two card edges.
  const double doubled = 2 * policy.map_card_inset + policy.map_gap * scale / 2;
  double control_width = policy.map_compact_control_width;
  if (stack_count > 1 && policy.window_chrome &&
      policy.window_chrome->stack_count_digit_width > 0) {
    const auto& metrics = *policy.window_chrome;
    const double stack_controls = metrics.padding_left + metrics.lights_margin_left +
        3 * metrics.light_size + 2 * metrics.gap + metrics.spread_favicon_width +
        StackCountWidth(stack_count, metrics) + metrics.action_gap + metrics.action_size +
        metrics.padding_right;
    control_width = std::max(control_width, std::ceil(stack_controls) + 1);
  }
  // Widths at or below the compact control budget retain the baseline.
  const double compact_limit =
      (world.width * scale - control_width) / 2;
  const double inset = std::clamp(doubled, policy.map_card_inset,
                                  std::max(policy.map_card_inset, compact_limit));
  // The screen gap's floor wins over the compact budget: two neighbours each
  // give half of what the projected world gap leaves short.
  if (policy.map_min_screen_gap <= 0) return inset;
  return std::max(inset, (policy.map_min_screen_gap - policy.map_gap * scale) / 2);
}
ViewportAllocation AllocateCanvasViewport(Bounds host, Mode mode) {
  const auto finite = [](Bounds r) {
    return std::isfinite(r.x) && std::isfinite(r.y) &&
        std::isfinite(r.width) && std::isfinite(r.height) &&
        std::isfinite(r.right()) && std::isfinite(r.bottom());
  };
  if (!finite(host) || host.width <= 0 || host.height <= 0) return {{}, false};
  if (mode != Mode::kMap) return {host, true};
  // Elastic travel (kMapVerticalMargin, 5% of the band) moves the band 4.5% of
  // the host, so even at its limit no window leaves the canvas. Stack edges are
  // not covered: in an upward overscroll they can briefly pass the canvas
  // before the camera springs back.
  const double margin = kMapCanvasMargin * host.height;
  return {{host.x, host.y + margin, host.width, host.height - 2 * margin}, true};
}
StackCue PlaceStackCue(Bounds card, std::size_t members, Mode mode,
                       Bounds viewport, const Policy& p) {
  StackCue cue;
  cue.footprint = card;
  if (mode == Mode::kFocus || members < 2) return cue;
  double near = mode == Mode::kMap ? p.map_stack_edge_drop_near
                                   : p.multitask_stack_edge_drop_near;
  double far = mode == Mode::kMap ? p.map_stack_edge_drop_far
                                  : p.multitask_stack_edge_drop_far;
  if (mode == Mode::kMap && far > 0) {
    // Never reach beyond the world reserve Map collision keeps clear.
    const double fit =
        std::min(1.0, kMapStackEdgeReserve * MapScale(viewport) / far);
    near *= fit;
    far *= fit;
  }
  cue.edges = std::min<std::size_t>(members - 1, 2);
  const std::array<std::pair<double, double>, 2> layers = {
      {{p.stack_edge_inset_near, near}, {p.stack_edge_inset_far, far}}};
  for (std::size_t i = 0; i < cue.edges; ++i)
    cue.edge_bounds[i] = {card.x + layers[i].first, card.bottom(),
                          std::max(0.0, card.width - 2 * layers[i].first),
                          layers[i].second};
  cue.footprint.height += layers[cue.edges - 1].second;
  return cue;
}
Bounds TuckedPlace(Bounds card, std::size_t depth, Mode mode, Bounds viewport,
                   const Policy& p) {
  if (depth == 0) return card;
  const std::size_t layer = std::min<std::size_t>(depth, 2);
  const auto cue = PlaceStackCue(card, layer + 1, mode, viewport, p);
  if (cue.edges < layer) return card;
  const auto edge = cue.edge_bounds[layer - 1];
  return {edge.x, card.y + edge.height, edge.width, card.height};
}
Bounds MapCollisionFootprint(const Card& card) {
  auto r = card.bounds;
  r.height += MapStackReserve(card);
  return r;
}
double MapTitleHeight(double width, const Policy& p) {
  if (p.window_chrome) return LayoutWindowChrome(width, *p.window_chrome).title.height;
  const double compact_below = p.map_compact_title_width.value_or(p.min_width);
  return width >= compact_below ? p.title_height : width < 134 ? 104 : 72;
}
double StackCountWidth(std::size_t count, const WindowChromeMetrics& metrics) {
  if (count < 2 || metrics.stack_count_digit_width <= 0) return 0;
  std::size_t digits = 1;
  for (auto number = count; number >= 10; number /= 10) ++digits;
  return metrics.stack_count_fixed_width + digits * metrics.stack_count_digit_width;
}
WindowChromeGeometry LayoutWindowChrome(
    double width, const WindowChromeMetrics& m,
    std::optional<std::size_t> stack_count) {
  WindowChromeGeometry result;
  width = std::max(0.0, width);
  const double lights_x = m.padding_left + m.lights_margin_left;
  const double lights_right = lights_x + 3 * m.light_size;
  const double full_actions = 4 * m.action_size + 3 * m.action_gap;
  const double full_minimum = lights_right + 2 * m.gap +
      m.identity_min_width + full_actions + m.padding_right;
  const bool one_row = width >= full_minimum;
  const bool identity_beside_lights = one_row ||
      width >= lights_right + m.gap + m.identity_min_width + m.padding_right;
  const bool navigation = width >= full_actions + m.padding_left + m.padding_right;
  result.lights = {lights_x, (m.title_height - m.light_size) / 2,
                    3 * m.light_size, m.light_size};
  const double identity_row = m.identity_height + 2 * m.row_padding;
  double bottom = m.title_height;
  if (identity_beside_lights) {
    const double left = lights_right + m.gap;
    const double right = width - m.padding_right -
        (one_row ? full_actions + m.gap : 0);
    result.identity = {left, (m.title_height - m.identity_height) / 2,
                         std::max(0.0, right - left), m.identity_height};
  } else {
    result.identity = {m.padding_left, bottom + m.row_padding,
        std::max(0.0, width - m.padding_left - m.padding_right), m.identity_height};
    bottom += identity_row;
  }
  const int first_action = navigation ? 0 : 2;
  const int count = 4 - first_action;
  const double actions_width = count * m.action_size + (count - 1) * m.action_gap;
  const double actions_x = width - m.padding_right - actions_width;
  const double actions_y = one_row ? (m.title_height - m.action_size) / 2
                                    : bottom + m.row_padding;
  for (int index = first_action; index < 4; ++index)
    result.actions[index] = {actions_x + (index - first_action) *
        (m.action_size + m.action_gap), actions_y, m.action_size, m.action_size};
  if (!one_row) bottom += m.action_size + 2 * m.row_padding;
  result.title = {0, 0, width, bottom};
  if (!stack_count || m.stack_count_digit_width <= 0) return result;

  auto& stack = result.actions[2];
  if (*stack_count < 2) {
    stack = {};
    return result;
  }
  const double count_width = StackCountWidth(*stack_count, m);
  const double left = one_row ? result.identity.x + m.gap : 0;
  double right = result.actions[3].x - m.action_gap;
  // Keep the existing title height and menu. Move navigation into that menu
  // if the count and both navigation controls cannot share the action row.
  if (navigation && right - left >= count_width + 2 * (m.action_size + m.action_gap)) {
    for (int i : {1, 0}) {
      result.actions[i].x = right - m.action_size;
      right = result.actions[i].x - m.action_gap;
    }
  } else {
    result.actions[0] = result.actions[1] = {};
  }
  const double fit = std::clamp(right - left, 0.0, count_width);
  stack = {right - fit, actions_y + (m.action_size - m.stack_count_height) / 2,
           fit, m.stack_count_height};
  if (one_row)
    result.identity.width = std::max(0.0, stack.x - m.gap - result.identity.x);
  return result;
}
double ClampMapCameraY(double y) {
  return std::clamp(y, -kMapVerticalMargin, kMapVerticalMargin);
}
Point ToWorld(Point p, Bounds v, double camera, double camera_y) {
  const double s = MapScale(v);
  return s > 0 ? Point{camera + (p.x - v.x) / s, camera_y + (p.y - v.y) / s}
               : Point{camera, camera_y};
}
Bounds ProjectMap(Bounds r, Bounds v, double camera, double camera_y) {
  const double s = MapScale(v);
  return {v.x + (r.x - camera) * s, v.y + (r.y - camera_y) * s, r.width * s,
          r.height * s};
}
Bounds ProjectMapCard(Bounds world, Bounds viewport, double camera_x,
                      double camera_y, double screen_inset) {
  auto shown = ProjectMap(world, viewport, camera_x, camera_y);
  shown.x += screen_inset;
  shown.y += screen_inset;
  shown.width -= 2 * screen_inset;
  shown.height -= 2 * screen_inset;
  return shown;
}
Bounds UnprojectMapCard(Bounds shown, Bounds viewport, double camera_x,
                        double camera_y, double screen_inset) {
  const auto first = ToWorld({shown.x - screen_inset, shown.y - screen_inset},
                             viewport, camera_x, camera_y);
  const auto last = ToWorld({shown.right() + screen_inset,
                             shown.bottom() + screen_inset}, viewport,
                            camera_x, camera_y);
  return {first.x, first.y, last.x - first.x, last.y - first.y};
}
Bounds ClampMap(Bounds r) {
  r.width = std::max(1.0, r.width);
  r.height = std::clamp(r.height, 1.0, kBandHeight);
  r.y = std::clamp(r.y, 0.0, kBandHeight - r.height);
  return r;
}
Bounds ClampMap(Bounds footprint, double reserve) {
  footprint.height -= reserve;
  footprint = ClampMap(footprint);
  footprint.height += reserve;
  return footprint;
}
Bounds ResizeMapBounds(Bounds initial, Point delta, bool from_left,
                       Minimum minimum) {
  auto result = initial;
  result.width = std::max(minimum.width,
      initial.width + (from_left ? -delta.x : delta.x));
  if (from_left) result.x = initial.right() - result.width;
  const double available = kBandHeight - initial.y;
  result.height = std::clamp(initial.height + delta.y,
                              std::min(available, minimum.height), available);
  return result;
}
Bounds SelectionBounds(Point first, Point last) {
  return {std::min(first.x, last.x), std::min(first.y, last.y),
          std::abs(last.x - first.x), std::abs(last.y - first.y)};
}
std::vector<Id> SelectRectangle(const std::vector<Card>& cards, Bounds region) {
  std::vector<Id> ids;
  if (region.width <= 0 || region.height <= 0) return ids;
  for (const auto& c : cards)
    if (Intersects(c.bounds, region)) ids.push_back(c.id);
  return ids;
}
std::vector<Placement> LayoutPlacements(const Layout& l, Bounds v,
                                        const Policy& p) {
  if (v.width <= 0 || v.height <= 0) return {};
  if (l.mode == Mode::kMap) {
    std::vector<Placement> result;
    for (const auto& c : l.cards)
      result.push_back({c.id, ProjectMapCard(c.bounds, v, l.camera_x,
                                             l.camera_y, MapCardInset(c.bounds, v, p, c.windows.size()))});
    return result;
  }
  if (l.mode == Mode::kFocus) {
    if (const auto* dock = FindMapDock(l, l.active))
      return PlaceMapDock(l, *dock, v, p).panes;
    return FindCard(l, l.active) ? std::vector<Placement>{{l.active, v}}
                                 : std::vector<Placement>{};
  }
  return l.tree ? PlaceTree(*l.tree, v, p, 1, MultitaskSpacing(p)).panes
                : std::vector<Placement>{};
}
}  // namespace holodesk::canvas
