// Copyright 2026 HoloDesk. All rights reserved.
#include "canvas_core/native_placement.h"
#include "canvas_core/native_window_geometry.h"

#include <cmath>
#include <limits>
#include <set>

namespace holodesk::canvas {
namespace {
bool FiniteBounds(Bounds r) {
  return std::isfinite(r.x) && std::isfinite(r.y) && std::isfinite(r.width) &&
         std::isfinite(r.height) && std::isfinite(r.right()) && std::isfinite(r.bottom());
}
std::optional<PlacementRect> FixedRect(Bounds r) {
  const auto x = PlacementFixed(r.x), y = PlacementFixed(r.y),
             w = PlacementFixed(r.width), h = PlacementFixed(r.height);
  if (!x || !y || !w || !h || *w <= 0 || *h <= 0) return {};
  return PlacementRect{*x, *y, *w, *h};
}
struct ProjectedNativeCard {
  std::string identifier;
  Id window = 0;
  std::int32_t stack = 0;
  double opacity = 1;
  Bounds body_dip;
  Bounds content_extent_dip;
  std::optional<NativeBodyPresentation> native_body;
};
std::optional<std::vector<ProjectedNativeCard>> CollectVisibleNativeCards(
    const Presentation& scene, const std::map<Id, std::string>& windows,
    Bounds viewport, double radius, double dip_to_logical) {
  if (!scene.native_placement_ready || !std::isfinite(dip_to_logical) ||
      dip_to_logical <= 0)
    return {};
  const Bounds logical_viewport{viewport.x * dip_to_logical,
                                viewport.y * dip_to_logical,
                                viewport.width * dip_to_logical,
                                viewport.height * dip_to_logical};
  if (!FixedRect(logical_viewport) ||
      !PlacementFixed(radius * dip_to_logical) || radius < 0)
    return {};
  std::set<Id> preview_cards;
  if (scene.stack_spread)
    preview_cards.insert(scene.stack_spread->card);
  for (const auto& spread : scene.gathering_spreads)
    preview_cards.insert(spread.card);
  std::set<Id> incoming;
  for (const auto& card : scene.cards)
    if (!card.retiring)
      incoming.insert(card.window);
  std::vector<ProjectedNativeCard> visible;
  for (std::size_t i = 0; i < scene.cards.size(); ++i) {
    const auto& card = scene.cards[i];
    const auto found = windows.find(card.window);
    if (found == windows.end() || preview_cards.contains(card.card) ||
        (card.retiring && incoming.contains(card.window)))
      continue;
    if (!std::isfinite(card.opacity) || card.opacity < 0 || card.opacity > 1)
      return {};
    if (!FiniteBounds(card.hits.content) || card.hits.content.width < 0 ||
        card.hits.content.height < 0 || !FiniteBounds(card.content_extent) ||
        card.content_extent.width < 0 || card.content_extent.height < 0)
      return {};
    if (card.opacity == 0 || card.hits.content.width == 0 ||
        card.hits.content.height == 0)
      continue;
    if (!Intersects(card.hits.content, viewport))
      continue;
    if (i > static_cast<std::size_t>(std::numeric_limits<std::int32_t>::max()))
      return {};
    if (card.content_extent.width <= 0 || card.content_extent.height <= 0)
      return {};
    if (card.native_body) {
      const auto& body = *card.native_body;
      if (body.bounds != card.hits.content ||
          body.dip_to_logical != dip_to_logical || body.scale_raw <= 0 ||
          body.logical_extent.width <= 0 || body.logical_extent.height <= 0)
        return {};
    }
    visible.push_back({found->second, card.window, static_cast<std::int32_t>(i),
                       card.opacity, card.hits.content, card.content_extent,
                       card.native_body});
  }
  return visible;
}
}  // namespace

bool ValidNativeIdentifier(std::string_view identifier) {
  return !identifier.empty() && identifier.size() <= 32 &&
      std::ranges::all_of(identifier, [](unsigned char c) { return c >= 32 && c <= 126; });
}
bool ValidResizeEdges(std::uint32_t edges) {
  constexpr std::uint32_t kKnown =
      kResizeEdgeTop | kResizeEdgeBottom | kResizeEdgeLeft | kResizeEdgeRight;
  if (!edges || (edges & ~kKnown))
    return false;
  if ((edges & kResizeEdgeTop) && (edges & kResizeEdgeBottom))
    return false;
  if ((edges & kResizeEdgeLeft) && (edges & kResizeEdgeRight))
    return false;
  return true;
}
bool ValidNativeCardIntent(const NativeCardIntent& intent) {
  if (!ValidNativeIdentifier(intent.identifier) || intent.scale <= 0 ||
      intent.radius < 0 || intent.clip.width <= 0 || intent.clip.height <= 0 ||
      intent.opacity <= 0 || intent.opacity > 256) {
    return false;
  }
  if (static_cast<std::uint32_t>(intent.anchor_mode) >
      static_cast<std::uint32_t>(NativeAnchorMode::kCenter)) {
    return false;
  }
  if (static_cast<std::uint32_t>(intent.size_policy) >
      static_cast<std::uint32_t>(NativeSizePolicy::kInteractiveDrag)) {
    return false;
  }
  const auto pref_w = ParseNativeDecimal(intent.preferred_width);
  const auto pref_h = ParseNativeDecimal(intent.preferred_height);
  if (!pref_w || !pref_h)
    return false;
  if (intent.size_policy != NativeSizePolicy::kRequestExtent &&
      (intent.preferred_width != "0" || intent.preferred_height != "0")) {
    return false;
  }
  return true;
}
bool ValidNativeCardIntents(std::span<const NativeCardIntent> intents,
                            std::size_t maximum) {
  if (intents.size() > maximum)
    return false;
  std::set<std::string_view> identifiers;
  std::set<std::int32_t> stacks;
  for (const auto& intent : intents) {
    if (!ValidNativeCardIntent(intent) ||
        !identifiers.insert(intent.identifier).second ||
        !stacks.insert(intent.stack).second) {
      return false;
    }
  }
  return true;
}
std::optional<std::int32_t> PlacementFixed(double value) {
  if (!std::isfinite(value)) return {};
  const double fixed = std::round(value * 256);
  if (fixed < std::numeric_limits<std::int32_t>::min() ||
      fixed > std::numeric_limits<std::int32_t>::max()) return {};
  return static_cast<std::int32_t>(fixed);
}
std::optional<std::vector<NativeCardIntent>> ProjectNativeCardIntents(
    const Presentation& scene, const std::map<Id, std::string>& windows,
    std::span<const NativeResizeIntent> resizes,
    Id interactive_resize_window, bool interactive_from_left,
    std::optional<Point> interactive_anchor_dip, Mode mode,
    Bounds viewport, double radius, double dip_to_logical,
    std::size_t maximum) {
  const auto visible =
      CollectVisibleNativeCards(scene, windows, viewport, radius, dip_to_logical);
  if (!visible)
    return {};
  const auto clip = FixedRect({viewport.x * dip_to_logical,
                               viewport.y * dip_to_logical,
                               viewport.width * dip_to_logical,
                               viewport.height * dip_to_logical});
  const auto radius_fixed = PlacementFixed(radius * dip_to_logical);
  if (!clip || !radius_fixed || *radius_fixed < 0)
    return {};
  std::vector<NativeCardIntent> result;
  for (const auto& card : *visible) {
    const auto opacity = PlacementFixed(card.opacity);
    if (!opacity || *opacity == 0)
      continue;
    std::int32_t scale_raw = 0;
    if (card.native_body) {
      scale_raw = card.native_body->scale_raw;
    } else {
      // place_card multiplies native logical extent directly by scale, so
      // dip_to_logical must be included when native_body is absent.
      const auto q = PlacementFixed((card.body_dip.width * dip_to_logical) /
                                    card.content_extent_dip.width);
      if (!q || *q <= 0)
        return {};
      scale_raw = *q;
    }
    const NativeResizeIntent* pending = nullptr;
    for (const auto& r : resizes) {
      if (r.window == card.window) {
        pending = &r;
        break;
      }
    }
    NativeAnchorMode anchor_mode = NativeAnchorMode::kTopLeft;
    double anchor_x_dip = card.body_dip.x;
    double anchor_y_dip = card.body_dip.y;
    NativeSizePolicy policy = NativeSizePolicy::kFollowNative;
    std::string pref_w = "0";
    std::string pref_h = "0";
    if (interactive_resize_window && card.window == interactive_resize_window) {
      policy = NativeSizePolicy::kInteractiveDrag;
      anchor_mode = interactive_from_left ? NativeAnchorMode::kTopRight
                                          : NativeAnchorMode::kTopLeft;
      if (interactive_anchor_dip) {
        anchor_x_dip = interactive_anchor_dip->x;
        anchor_y_dip = interactive_anchor_dip->y;
      } else if (interactive_from_left) {
        anchor_x_dip = card.body_dip.right();
      }
    } else if (mode == Mode::kFocus) {
      anchor_mode = NativeAnchorMode::kCenter;
      anchor_x_dip = card.body_dip.x + card.body_dip.width / 2.0;
      anchor_y_dip = card.body_dip.y + card.body_dip.height / 2.0;
      if (pending) {
        policy = NativeSizePolicy::kRequestExtent;
        pref_w = FormatNativeDecimal(pending->resize.requested.width);
        pref_h = FormatNativeDecimal(pending->resize.requested.height);
      }
    } else if (pending) {
      policy = NativeSizePolicy::kRequestExtent;
      pref_w = FormatNativeDecimal(pending->resize.requested.width);
      pref_h = FormatNativeDecimal(pending->resize.requested.height);
      if (pending->from_left) {
        anchor_mode = NativeAnchorMode::kTopRight;
        anchor_x_dip = card.body_dip.right();
      }
    }
    const auto ax = PlacementFixed(anchor_x_dip * dip_to_logical);
    const auto ay = PlacementFixed(anchor_y_dip * dip_to_logical);
    if (!ax || !ay || pref_w.empty() || pref_h.empty())
      return {};
    result.push_back({card.identifier, *ax, *ay, anchor_mode, scale_raw,
                      *radius_fixed, *clip, card.stack, *opacity, policy,
                      std::move(pref_w), std::move(pref_h)});
  }
  if (!ValidNativeCardIntents(result, maximum))
    return {};
  return result;
}

CanvasPlacementLedger::CanvasPlacementLedger() = default;
CanvasPlacementLedger::~CanvasPlacementLedger() = default;

bool CanvasPlacementLedger::StartSession(std::uint64_t session, std::uint32_t frames,
                                        std::uint32_t placements) {
  EndSession();
  if (!session || session <= session_ || !frames || !placements)
    return false;
  session_ = session;
  last_frame_ = 0;
  max_placements_ = placements;
  capacity_ = std::min<std::size_t>(frames, kMaxPendingFrames);
  active_ = true;
  return true;
}
void CanvasPlacementLedger::EndSession() {
  active_ = false;
  configured_ = false;
  configuration_ = 0;
  frames_.clear();
  presented_.reset();
}
bool CanvasPlacementLedger::Configure(std::uint32_t serial) {
  // Initial zero is valid. Geometry epochs then increase strictly without
  // wrapping; stale work cannot acquire a new session's configuration.
  if (!active_ || (configured_ && serial <= configuration_)) return false;
  configuration_ = serial;
  configured_ = true;
  // A fully captured transaction may already be submitted to an output. The
  // browser receives no submission event, so retain it for its real terminal
  // outcome. Incomplete captures cannot have reached an output and are stale.
  std::erase_if(frames_, [](const auto& entry) {
    return !entry.second.captured[0] || !entry.second.captured[1];
  });
  return true;
}
std::optional<CanvasFrameTag> CanvasPlacementLedger::Begin(
    std::vector<NativeCardIntent> placements,
    std::array<CanvasLayerSource, 2> sources) {
  if (!active_ || !configured_ || frames_.size() >= capacity_ ||
      last_frame_ == std::numeric_limits<std::uint64_t>::max() ||
      !sources[0].host || !sources[1].host ||
      !ValidNativeCardIntents(placements, max_placements_))
    return {};
  const CanvasFrameTag tag{session_, ++last_frame_};
  frames_.emplace(tag.frame, PendingFrame{{tag, configuration_, sources,
                                          std::move(placements)}, {}});
  return tag;
}
const CanvasPlacementFrame* CanvasPlacementLedger::Pending(CanvasFrameTag tag) const {
  if (!active_ || tag.session != session_) return nullptr;
  const auto found = frames_.find(tag.frame);
  return found == frames_.end() ? nullptr : &found->second.frame;
}
bool CanvasPlacementLedger::Issued(CanvasFrameTag tag) const {
  return tag.session && tag.session == session_ && tag.frame && tag.frame <= last_frame_;
}
LayerCommitResult CanvasPlacementLedger::CaptureLayer(
    CanvasFrameTag tag, CanvasLayer layer, CanvasLayerSource source) {
  const auto index = static_cast<unsigned>(layer);
  if (index > 1) return LayerCommitResult::kInvalid;
  if (!active_ || tag.session != session_) return LayerCommitResult::kDiscard;
  const auto found = frames_.find(tag.frame);
  if (found == frames_.end())
    return Issued(tag) ? LayerCommitResult::kDiscard : LayerCommitResult::kInvalid;
  auto& frame = found->second;
  if (frame.captured[index] || source != frame.frame.sources[index])
    return LayerCommitResult::kInvalid;
  frame.captured[index] = true;
  return LayerCommitResult::kCapture;
}
bool CanvasPlacementLedger::Presented(CanvasFrameTag tag) {
  if (!active_ || tag.session != session_) return false;
  const auto found = frames_.find(tag.frame);
  if (found == frames_.end() || !found->second.captured[0] || !found->second.captured[1])
    return false;
  // Feedback from different outputs may arrive out of order. A real older
  // receipt is terminal too, but never rolls the selected scene backward.
  if (!presented_ || tag.frame > presented_->tag.frame)
    presented_ = found->second.frame;
  frames_.erase(found);
  return true;
}
bool CanvasPlacementLedger::Remove(CanvasFrameTag tag) {
  return active_ && tag.session == session_ && frames_.erase(tag.frame) != 0;
}
bool CanvasPlacementLedger::Discarded(CanvasFrameTag tag) { return Remove(tag); }
bool CanvasPlacementLedger::Cancel(CanvasFrameTag tag) {
  const auto found = frames_.find(tag.frame);
  if (!active_ || tag.session != session_ || found == frames_.end() ||
      (found->second.captured[0] && found->second.captured[1])) return false;
  return Remove(tag);
}

CanvasShellFocusPolicy::CanvasShellFocusPolicy() = default;
CanvasShellFocusPolicy::~CanvasShellFocusPolicy() = default;

void CanvasShellFocusPolicy::Reset() {
  focus_ = {};
  last_sent_action_id_ = 0;
}

void CanvasShellFocusPolicy::ObserveFocusChanged(std::string_view identifier,
                                                 bool unavailable) {
  if (unavailable) {
    focus_ = {CompositorFocusKind::kUnavailable, {}};
  } else if (identifier.empty()) {
    focus_ = {CompositorFocusKind::kShell, {}};
  } else {
    focus_ = {CompositorFocusKind::kNative, std::string(identifier)};
  }
}

void CanvasShellFocusPolicy::NoteNativeFocusRequested() {
  if (focus_.kind == CompositorFocusKind::kShell) {
    focus_ = {CompositorFocusKind::kUnknown, {}};
  }
}

void CanvasShellFocusPolicy::NoteNativeWindowClosed(
    std::string_view identifier) {
  if (focus_.kind == CompositorFocusKind::kNative && !identifier.empty() &&
      focus_.native_id == identifier) {
    focus_ = {CompositorFocusKind::kUnknown, {}};
  }
}

ShellFocusAction CanvasShellFocusPolicy::Evaluate(
    ShellFocusTarget target,
    bool user_initiated,
    std::uint64_t user_action_id) const {
  if (!user_initiated || user_action_id == 0) {
    return ShellFocusAction::kDoNotSend;
  }
  if (target != ShellFocusTarget::kShell) {
    return ShellFocusAction::kDoNotSend;
  }
  if (focus_.kind == CompositorFocusKind::kShell) {
    return ShellFocusAction::kDoNotSend;
  }
  if (user_action_id == last_sent_action_id_) {
    return ShellFocusAction::kDoNotSend;
  }
  return ShellFocusAction::kSendShellFocus;
}

void CanvasShellFocusPolicy::RecordSent(std::uint64_t user_action_id) {
  if (user_action_id != 0) {
    last_sent_action_id_ = user_action_id;
  }
}

ShellFocusAction CanvasShellFocusPolicy::Decide(
    ShellFocusTarget target,
    bool user_initiated,
    std::uint64_t user_action_id) {
  const ShellFocusAction action =
      Evaluate(target, user_initiated, user_action_id);
  if (action == ShellFocusAction::kSendShellFocus) {
    RecordSent(user_action_id);
  }
  return action;
}
}  // namespace holodesk::canvas
