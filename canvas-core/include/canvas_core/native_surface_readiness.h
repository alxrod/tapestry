// Copyright 2026 The HoloDesk Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
#ifndef HOLODESK_CORE_LAYOUT_NATIVE_SURFACE_READINESS_H_
#define HOLODESK_CORE_LAYOUT_NATIVE_SURFACE_READINESS_H_

#include <cstdint>
#include <optional>

namespace holodesk::canvas {
// Adapter-issued identities, not OS configure acknowledgments. State changes
// name source topology/geometry; ordinary content frames keep the same state.
struct NativeSceneStamp {
  std::uint64_t configure = 0, state = 0;
  bool operator==(const NativeSceneStamp&) const = default;
};

inline std::optional<NativeSceneStamp> NativeSceneForPresentation(
    bool desired_configure_delivered, bool frame_readable, NativeSceneStamp actual) {
  if (!desired_configure_delivered || !frame_readable ||
      !actual.configure || !actual.state) return std::nullopt;
  return actual;
}
inline bool NativeScenePresentationMatches(
    NativeSceneStamp submitted, NativeSceneStamp actual) {
  return submitted.configure && submitted.state && submitted == actual;
}

// Recovery is event-driven. A failed handoff cannot reopen indefinitely just
// because an unchanged live producer sends newer content frames every refresh.
class NativeSceneReadiness {
 public:
  bool Observe(std::uint64_t state, bool frame_readable) {
    if (!frame_readable || !state || state == last_readable_state_) return false;
    last_readable_state_ = state;
    return true;
  }
 private:
  std::uint64_t last_readable_state_ = 0;
};
}  // namespace holodesk::canvas
#endif  // HOLODESK_CORE_LAYOUT_NATIVE_SURFACE_READINESS_H_
