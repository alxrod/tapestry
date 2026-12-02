// Copyright 2026 HoloDesk. All rights reserved.
#include "canvas_core/native_window_geometry.h"
#include "canvas_core/motion_layer.h"
#include "canvas_core/motion_plan.h"
#include "canvas_core/native_placement.h"

#include <array>
#include <bit>
#include <charconv>
#include <limits>
#include <memory>

namespace holodesk::canvas {
namespace {
bool Positive(NativeExtent value) {
  return std::isfinite(value.width) && value.width > 0 &&
         std::isfinite(value.height) && value.height > 0;
}
bool Finite(Bounds value) {
  return std::isfinite(value.x) && std::isfinite(value.y) &&
         std::isfinite(value.width) && std::isfinite(value.height) &&
         std::isfinite(value.right()) && std::isfinite(value.bottom());
}
bool Valid(const NativeWindowConstraint& value) {
  return ValidNativeGeometry(value.geometry) && std::isfinite(value.logical_to_world) &&
         value.logical_to_world > 0;
}
double ClampAxis(double value, double minimum, double maximum) {
  return std::clamp(value, minimum,
      maximum > 0 ? maximum : std::numeric_limits<double>::infinity());
}
std::optional<Bounds> Intersection(Bounds a, Bounds b) {
  const double x = std::max(a.x, b.x), y = std::max(a.y, b.y);
  const double right = std::min(a.right(), b.right()), bottom = std::min(a.bottom(), b.bottom());
  if (right <= x || bottom <= y) return {};
  return Bounds{x, y, right - x, bottom - y};
}
bool Subtract(std::vector<Bounds>& fragments, Bounds cut, std::size_t maximum) {
  std::vector<Bounds> result;
  for (const auto r : fragments) {
    const auto overlap = Intersection(r, cut);
    if (!overlap) result.push_back(r);
    else {
      const auto add = [&](Bounds part) {
        if (part.width > 0 && part.height > 0) result.push_back(part);
      };
      add({r.x, r.y, r.width, overlap->y - r.y});
      add({r.x, overlap->bottom(), r.width, r.bottom() - overlap->bottom()});
      add({r.x, overlap->y, overlap->x - r.x, overlap->height});
      add({overlap->right(), overlap->y, r.right() - overlap->right(), overlap->height});
    }
    if (result.size() > maximum) return false;
  }
  fragments = std::move(result);
  return true;
}
}  // namespace

bool ValidNativeGeometry(const NativeWindowGeometry& geometry) {
  const auto& [available, extent, minimum, maximum] = geometry;
  for (double value : {extent.width, extent.height, minimum.width, minimum.height,
                       maximum.width, maximum.height})
    if (!std::isfinite(value) || value < 0 || (value == 0 && std::signbit(value))) return false;
  if (!available) return extent == NativeExtent{} && minimum == NativeExtent{} && maximum == NativeExtent{};
  return Positive(extent) && (!maximum.width || maximum.width >= minimum.width) &&
         (!maximum.height || maximum.height >= minimum.height);
}
bool NativeExtentWithinLimits(const NativeWindowGeometry& geometry, NativeExtent extent) {
  return ValidNativeGeometry(geometry) && geometry.available && Positive(extent) &&
         extent.width >= geometry.minimum.width && extent.height >= geometry.minimum.height &&
         (!geometry.maximum.width || extent.width <= geometry.maximum.width) &&
         (!geometry.maximum.height || extent.height <= geometry.maximum.height);
}
NativeResizeAxes NativeResizableAxes(const NativeWindowGeometry& geometry) {
  if (!ValidNativeGeometry(geometry) || !geometry.available) return {};
  return {!(geometry.maximum.width > 0 && geometry.minimum.width == geometry.maximum.width),
          !(geometry.maximum.height > 0 && geometry.minimum.height == geometry.maximum.height)};
}
std::optional<NativeResize> ClampNativeResize(
    const NativeWindowConstraint& value, Bounds before, Bounds desired, bool from_left) {
  if (!Valid(value) || !value.geometry.available || !Finite(before) || !Finite(desired) ||
      before.width <= 0 || before.height <= 0) return {};
  const auto& geometry = value.geometry;
  NativeExtent requested{desired.width / value.logical_to_world,
                         desired.height / value.logical_to_world};
  if (!std::isfinite(requested.width) || !std::isfinite(requested.height)) return {};
  requested.width = ClampAxis(requested.width, geometry.minimum.width, geometry.maximum.width);
  requested.height = ClampAxis(requested.height, geometry.minimum.height, geometry.maximum.height);
  if (!NativeExtentWithinLimits(geometry, requested)) return {};
  Bounds body{desired.x, desired.y, requested.width * value.logical_to_world,
             requested.height * value.logical_to_world};
  if (from_left) body.x = before.right() - body.width;
  if (!Finite(body) || body.width <= 0 || body.height <= 0) return {};
  return NativeResize{requested, body};
}
std::optional<Bounds> ObservedNativeBody(const NativeWindowConstraint& value, Point origin) {
  if (!Valid(value) || !NativeExtentWithinLimits(value.geometry, value.geometry.extent)) return {};
  Bounds body{origin.x, origin.y, value.geometry.extent.width * value.logical_to_world,
              value.geometry.extent.height * value.logical_to_world};
  if (!Finite(body) || body.width <= 0 || body.height <= 0) return {};
  return body;
}

std::optional<PresentedCard> ResolveNativeCard(
    PresentedCard card, const NativeWindowConstraint& constraint, Mode mode,
    const Policy& policy, double zoom, double dip_to_logical) {
  if (!Valid(constraint) || !NativeExtentWithinLimits(constraint.geometry, constraint.geometry.extent) ||
      !Finite(card.bounds) || !std::isfinite(zoom) || zoom <= 0 ||
      !std::isfinite(dip_to_logical) || dip_to_logical <= 0) return {};
  auto scale = PlacementFixed(constraint.logical_to_world * zoom * dip_to_logical);
  if (!scale || *scale <= 0) return {};
  // With a screen gap floor (map_min_screen_gap), the window fills the inset
  // rectangle that floor is measured on, both ways, with its title bar above
  // it in the room MapTitleReserve keeps below the card: drawn at its full
  // size from the inset corner, it would reach into the gap on the far sides.
  const bool fit_map = mode == Mode::kMap && policy.map_min_screen_gap > 0 &&
                       card.bounds.width > 0 && card.bounds.height > 0;
  const double slot_width = card.bounds.width;
  if (fit_map) {
    if (const auto full = ProjectNativeDimension(constraint.geometry.extent.width, *scale)) {
      const double full_width = *full / 256. / dip_to_logical;
      // Rounded down: the scale has 1/256 steps, and a step up would draw the
      // window a few pixels past its inset, into the gap.
      const double fit = std::floor(*scale * slot_width / full_width);
      if (slot_width < full_width - 1e-6 && fit >= 1) scale = static_cast<std::int32_t>(fit);
    }
  }
  const auto width = ProjectNativeDimension(constraint.geometry.extent.width, *scale);
  const auto height = ProjectNativeDimension(constraint.geometry.extent.height, *scale);
  if (!width || !height) return {};
  const auto dip = [dip_to_logical](std::int32_t value) { return value / 256. / dip_to_logical; };
  // Fitted, the box is the inset rectangle exactly; the window is drawn to
  // cover it, cropping a few pixels of one side when the shapes differ.
  const double body_width = fit_map ? slot_width : dip(*width);
  const double body_height = fit_map ? card.bounds.height : dip(*height);
  double origin_x = card.bounds.x;
  double origin_y = card.bounds.y;
  const double title = mode == Mode::kMultitask && policy.hairline_title_bars
      ? policy.hairline_strip
      : MotionTitleHeight({origin_x, origin_y, body_width,
                           std::numeric_limits<double>::infinity()},
                          mode, policy);
  if (!std::isfinite(title) || title < 0) return {};
  // Center max-clamped or smaller native cards inside their Focus slot
  // (viewport in solo Focus, dock slot in Focus docks) so they never pin under
  // top or left desktop bars (SF4).
  if (mode == Mode::kFocus) {
    if (body_width < card.bounds.width)
      origin_x += (card.bounds.width - body_width) / 2.0;
    const double total_height = body_height + title;
    if (total_height < card.bounds.height)
      origin_y += (card.bounds.height - total_height) / 2.0;
  }
  const auto x = PlacementFixed(origin_x * dip_to_logical);
  const auto y = PlacementFixed((origin_y + title) * dip_to_logical);
  if (!x || !y) return {};
  const Bounds body{dip(*x), dip(*y), body_width, body_height};
  card.bounds = {body.x, body.y - title, body.width, body.height + title};
  if (!Finite(card.bounds) || !Finite(body)) return {};
  const auto axes = NativeResizableAxes(constraint.geometry);
  card.native_body = NativeBodyPresentation{body,
      {0, 0, constraint.geometry.extent.width, constraint.geometry.extent.height},
      *scale, dip_to_logical, axes.width, axes.height};
  // Keep the same captured phase while rebuilding the header at the actual
  // body width. Its spring can cover content but never changes its geometry.
  card.hairline = mode == Mode::kMultitask && policy.hairline_title_bars
      ? MotionHairlineBar(card.bounds, policy, card.hairline.open, card.hairline.drop)
      : HairlineBar{};
  card.hits = MotionHitRegions(card.bounds, mode, policy, card.hairline, card.stack_size);
  card.hits.content = body;
  if (mode != Mode::kMap || (!axes.width && !axes.height)) card.hits.resize = card.hits.resize_left = {};
  card.content_extent = {0, 0, constraint.geometry.extent.width * constraint.logical_to_world,
                         constraint.geometry.extent.height * constraint.logical_to_world};
  if (!Finite(card.content_extent)) return {};
  card.native_overlay_clips.clear();
  card.native_chrome_input_clips.clear();
  return card;
}

bool ResolveNativeChromeOverlays(std::span<PresentedCard> cards, Bounds viewport,
                                 std::size_t maximum, const Policy& policy) {
  if (!Finite(viewport) || viewport.width <= 0 || viewport.height <= 0 ||
      !std::isfinite(policy.resize_outset) || !std::isfinite(policy.resize_inside))
    return false;
  std::vector<std::vector<Bounds>> masks(cards.size());
  std::vector<std::vector<Bounds>> input(cards.size());
  std::size_t total = 0;
  for (std::size_t i = 0; i < cards.size(); ++i) {
    const auto& card = cards[i];
    if (!card.native_body) continue;
    const auto opacity = PlacementFixed(card.opacity);
    if (!opacity || card.opacity < 0 || card.opacity > 1 || !Finite(card.bounds) ||
        !Finite(card.hairline.bar) || !Finite(card.hairline.tab) ||
        !Finite(card.hits.title) || !Finite(card.hits.resize) ||
        !Finite(card.hits.resize_left)) return false;
    if (*opacity == 0) continue;
    for (bool foreground : {true, false}) {
      auto& mask = foreground ? masks[i] : input[i];
      std::vector<Bounds> regions;
      if (foreground) {
        if (card.hairline.shown) regions = {card.hairline.bar, card.hairline.tab};
      } else {
        regions = {card.hits.title, card.hairline.tab};
        const auto resize = MapResizeHitRegions(card.hits, policy);
        regions.insert(regions.end(), resize.begin(), resize.end());
      }
      for (Bounds region : regions) {
        if (!Finite(region)) return false;
        const auto within_pane = foreground ? Intersection(region, card.bounds) : std::optional(region);
        if (!within_pane) continue;
        const auto visible = Intersection(*within_pane, viewport);
        if (!visible) continue;
        std::vector<Bounds> fragments{*visible};
        // Union the bar and tab without painting the intersection twice.
        for (const auto previous : mask)
          if (!Subtract(fragments, previous, maximum)) return false;
        for (std::size_t front = i + 1; front < cards.size(); ++front) {
          const auto& occluder = cards[front];
          const auto alpha = PlacementFixed(occluder.opacity);
          if (!alpha || occluder.opacity < 0 || occluder.opacity > 1 || !Finite(occluder.bounds) ||
              occluder.bounds.width < 0 || occluder.bounds.height < 0)
            return false;
          // Input-disabled and fading front cards still cover those behind.
          // This also clips behind web bodies painted in the base layer.
          if (*alpha > 0 && !Subtract(fragments, occluder.bounds, maximum)) return false;
        }
        if (fragments.size() > maximum - std::min(maximum, total)) return false;
        total += fragments.size();
        mask.insert(mask.end(), fragments.begin(), fragments.end());
      }
    }
  }
  for (std::size_t i = 0; i < cards.size(); ++i) {
    cards[i].native_overlay_clips = std::move(masks[i]);
    cards[i].native_chrome_input_clips = std::move(input[i]);
  }
  return true;
}
bool NativeChromeOverlayHit(const PresentedCard& card, Point point) {
  return card.interactive && !card.retiring && card.native_body &&
      std::ranges::any_of(card.native_overlay_clips, [point](Bounds r) { return r.contains(point); });
}
bool NativeChromeOverlayIntersects(const PresentedCard& card, Bounds target) {
  return card.interactive && !card.retiring && card.native_body && Finite(target) &&
      std::ranges::any_of(card.native_overlay_clips, [target](Bounds r) { return Intersection(r, target).has_value(); });
}
bool NativeChromeInputHit(const PresentedCard& card, Point point) {
  return card.interactive && !card.retiring && card.native_body &&
      std::ranges::any_of(card.native_chrome_input_clips, [point](Bounds r) { return r.contains(point); });
}
bool NativeChromeInputIntersects(const PresentedCard& card, Bounds target) {
  return card.interactive && !card.retiring && card.native_body && Finite(target) &&
      std::ranges::any_of(card.native_chrome_input_clips, [target](Bounds r) { return Intersection(r, target).has_value(); });
}
std::vector<Bounds> NativeResizeInputClips(const PresentedCard& card) {
  if (!card.interactive || card.retiring || !card.native_body) return {};
  const Bounds band = ResizeHandleBand(card.hits);
  if (!Finite(band) || band.width <= 0 || band.height <= 0) return {};
  std::vector<Bounds> clips;
  for (const auto hit : card.native_chrome_input_clips) {
    if (const auto overlap = Intersection(hit, band))
      clips.push_back(*overlap);
  }
  return clips;
}

NativeGeometryState::NativeGeometryState() = default;
NativeGeometryState::~NativeGeometryState() = default;
NativeGeometryState::NativeGeometryState(const NativeGeometryState&) = default;
NativeGeometryState& NativeGeometryState::operator=(const NativeGeometryState&) = default;
NativeGeometryState::NativeGeometryState(NativeGeometryState&&) noexcept = default;
NativeGeometryState& NativeGeometryState::operator=(NativeGeometryState&&) noexcept = default;
bool NativeGeometryState::Track(Id window) {
  if (!window) return false;
  native_.insert(window);
  return true;
}
void NativeGeometryState::Retire(Id window) {
  native_.erase(window);
  observations_.erase(window);
  intents_.erase(window);
}
bool NativeGeometryState::Publish(
    NativeGeometryEpoch epoch, std::map<Id, NativeWindowConstraint> observations) {
  if (!epoch.session || epoch.session < epoch_.session ||
      (epoch.session == epoch_.session && (!active_ || epoch.configuration <= epoch_.configuration)))
    return false;
  for (const auto& [window, constraint] : observations)
    if (!native_.contains(window) || !Valid(constraint)) return false;
  observations_ = std::move(observations);
  intents_.clear();  // Unsubmitted old-epoch intentions cannot survive publication.
  epoch_ = epoch;
  active_ = true;
  return true;
}
bool NativeGeometryState::Bind(NativeGeometryEpoch epoch, Id window, NativeWindowConstraint constraint) {
  if (!active_ || epoch != epoch_ || !native_.contains(window) || !Valid(constraint)) return false;
  const auto found = observations_.find(window);
  if (found != observations_.end()) return found->second == constraint;
  observations_.emplace(window, constraint);
  return true;
}
bool NativeGeometryState::UpdateObservation(NativeGeometryEpoch epoch,
                                            Id window,
                                            NativeWindowConstraint constraint) {
  if (!active_ || epoch != epoch_ || !native_.contains(window) || !Valid(constraint))
    return false;
  const auto old = observations_.find(window);
  const bool extent_changed =
      old != observations_.end() && old->second.geometry.available &&
      constraint.geometry.available &&
      old->second.geometry.extent != constraint.geometry.extent;
  observations_.insert_or_assign(window, constraint);
  if (const auto intent = intents_.find(window); intent != intents_.end()) {
    if (!constraint.geometry.available ||
        !NativeExtentWithinLimits(constraint.geometry,
                                  intent->second.resize.requested) ||
        intent->second.resize.requested == constraint.geometry.extent ||
        (intent->second.dispatched && extent_changed)) {
      intents_.erase(intent);
    }
  }
  return true;
}
bool NativeGeometryState::ConsumeIntent(Id window, std::uint64_t sequence) {
  if (!active_)
    return false;
  const auto found = intents_.find(window);
  if (found == intents_.end() || found->second.sequence != sequence ||
      found->second.dispatched)
    return false;
  found->second.dispatched = true;
  return true;
}
bool NativeGeometryState::RestoreIntent(Id window, std::uint64_t sequence) {
  if (!active_)
    return false;
  const auto found = intents_.find(window);
  if (found == intents_.end() || found->second.sequence != sequence ||
      !found->second.dispatched)
    return false;
  found->second.dispatched = false;
  return true;
}
void NativeGeometryState::End() {
  active_ = false;
  observations_.clear();
  intents_.clear();
}
NativeGeometrySnapshot NativeGeometryState::Snapshot(double dip_to_logical) const {
  return {epoch_, native_, active_ ? observations_ : std::map<Id, NativeWindowConstraint>{}, dip_to_logical};
}
std::optional<NativeWindowConstraint> NativeGeometryState::Constraint(Id window) const {
  const auto found = observations_.find(window);
  if (!active_ || found == observations_.end()) return {};
  return found->second;
}
std::optional<NativeResize> NativeGeometryState::Request(
    Id window, Bounds before, Bounds desired, bool from_left) {
  const auto constraint = Constraint(window);
  if (!constraint) return {};
  const auto resize = ClampNativeResize(*constraint, before, desired, from_left);
  if (!resize) return {};
  // A request equal to the observation needs no configure. An older native
  // configure already sent cannot be revoked; any later actual app response
  // must still be followed rather than silently forced back to this request.
  if (resize->requested == constraint->geometry.extent) {
    intents_.erase(window);
    return resize;
  }
  const auto previous = intents_.find(window);
  if (previous != intents_.end() && previous->second.resize.requested == resize->requested) {
    if (!previous->second.dispatched) {
      previous->second.resize = *resize;
      previous->second.from_left = from_left;
    }
    return resize; // Includes already dispatched intents: no timer retries.
  }
  if (sequence_ == std::numeric_limits<std::uint64_t>::max()) return {};
  intents_.insert_or_assign(
      window,
      NativeResizeIntent{window, ++sequence_, epoch_, *resize, false, from_left});
  return resize;
}
std::vector<NativeResizeIntent> NativeGeometryState::Pending() const {
  std::vector<NativeResizeIntent> result;
  for (const auto& [window, intent] : intents_)
    if (!intent.dispatched) result.push_back(intent);
  return result;
}
void NativeGeometryState::DiscardPending(Id window) {
  const auto found = intents_.find(window);
  if (found != intents_.end() && !found->second.dispatched) intents_.erase(found);
}

std::optional<std::int32_t> ProjectNativeDimension(double native, std::int32_t scale) {
  static_assert(sizeof(double) == sizeof(std::uint64_t) && std::numeric_limits<double>::is_iec559);
  if (!std::isfinite(native) || native <= 0 || scale <= 0) return {};
  const auto bits = std::bit_cast<std::uint64_t>(native);
  const auto exponent_bits = static_cast<unsigned>((bits >> 52) & 0x7ff);
  const std::uint64_t significand = (bits & ((std::uint64_t{1} << 52) - 1)) |
      (exponent_bits ? std::uint64_t{1} << 52 : 0);
  const int exponent = exponent_bits ? static_cast<int>(exponent_bits) - 1023 - 52 : -1074;
  // A 53-bit significand times a positive 31-bit integer needs at most 84
  // bits. Two words suffice without compiler-specific integer extensions.
  const auto low_product = (significand & 0xffffffffu) * static_cast<std::uint32_t>(scale);
  const auto upper_product = (significand >> 32) * static_cast<std::uint32_t>(scale) + (low_product >> 32);
  const std::uint64_t low = (upper_product << 32) | (low_product & 0xffffffffu);
  const std::uint64_t high = upper_product >> 32;
  constexpr auto maximum = static_cast<std::uint64_t>(std::numeric_limits<std::int32_t>::max());
  std::uint64_t whole = 0;
  bool half = false, remainder = false;
  if (exponent >= 0) {
    if (high || exponent >= 31 || low > (maximum >> exponent)) return {};
    whole = low << exponent;
  } else {
    const unsigned shift = static_cast<unsigned>(-exponent);
    if (shift < 64) {
      if (high >> shift) return {};
      whole = (high << (64 - shift)) | (low >> shift);
      half = (low >> (shift - 1)) & 1;
      remainder = (low & ((std::uint64_t{1} << (shift - 1)) - 1)) != 0;
    } else if (shift == 64) {
      whole = high;
      half = low >> 63;
      remainder = (low & ((std::uint64_t{1} << 63) - 1)) != 0;
    } else {
      const unsigned upper_shift = shift - 64;
      if (upper_shift >= 64) return {};
      whole = high >> upper_shift;
      half = (high >> (upper_shift - 1)) & 1;
      remainder = low || (high & ((std::uint64_t{1} << (upper_shift - 1)) - 1));
    }
    if (whole > maximum) return {};
    if (half && (remainder || (whole & 1))) ++whole;
  }
  if (!whole || whole > maximum) return {};
  return static_cast<std::int32_t>(whole);
}
std::string FormatNativeDecimal(double value) {
  if (!std::isfinite(value) || value < 0 || (value == 0 && std::signbit(value)))
    return {};
  if (value == 0)
    return "0";
  std::array<char, 64> buffer{};
  const auto [ptr, ec] = std::to_chars(
      std::to_address(buffer.begin()), std::to_address(buffer.end()), value,
      std::chars_format::general);
  if (ec != std::errc{})
    return {};
  const auto length = static_cast<std::size_t>(ptr - std::to_address(buffer.begin()));
  if (length == 0 || length > 32)
    return {};
  return std::string(std::to_address(buffer.begin()), length);
}
std::optional<double> ParseNativeDecimal(std::string_view value) {
  if (value.empty() || value.size() > 32)
    return {};
  std::size_t i = 0;
  const auto digit = [](char c) { return c >= '0' && c <= '9'; };
  if (value[i] == '0') {
    ++i;
  } else {
    if (value[i] < '1' || value[i] > '9')
      return {};
    while (i < value.size() && digit(value[i]))
      ++i;
  }
  if (i < value.size() && value[i] == '.') {
    const auto first = ++i;
    while (i < value.size() && digit(value[i]))
      ++i;
    if (i == first)
      return {};
  }
  if (i < value.size() && (value[i] == 'e' || value[i] == 'E')) {
    ++i;
    if (i < value.size() && (value[i] == '+' || value[i] == '-'))
      ++i;
    const auto first = i;
    while (i < value.size() && digit(value[i]))
      ++i;
    if (i == first)
      return {};
  }
  if (i != value.size())
    return {};
  double result = 0;
  const auto* begin = std::to_address(value.begin());
  const auto* end = std::to_address(value.end());
  const auto parsed = std::from_chars(begin, end, result);
  if (parsed.ec != std::errc{} || parsed.ptr != end || !std::isfinite(result))
    return {};
  return result;
}
}  // namespace holodesk::canvas
