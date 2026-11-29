#ifndef HOLODESK_CORE_LAYOUT_COMMAND_DELIVERY_H_
#define HOLODESK_CORE_LAYOUT_COMMAND_DELIVERY_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace holodesk::canvas {

// The physical keys that can be the Map key, whose lone tap toggles Map.
enum class MapKey { kRightCommand, kLeftCommand, kRightAlt, kRightControl, kCapsLock };

// The physical keys a canvas host tells apart: the modifiers and Caps Lock.
// Every other key is kOther, and is never identified further, so neither
// classification nor diagnostics can carry a page's key identities.
enum class HostKey {
  kOther,
  kLeftCommand,
  kRightCommand,
  kLeftAlt,
  kRightAlt,
  kLeftControl,
  kRightControl,
  kLeftShift,
  kRightShift,
  kCapsLock,
};
inline constexpr std::size_t kHostKeyCount = 10;

// Its saved identity, a stable lowercase id ("right-command", "left-command",
// "right-alt", "right-control", "caps-lock"), and back. Any other string names
// no key.
std::string_view MapKeyId(MapKey key);
std::optional<MapKey> MapKeyFromId(std::string_view id);
HostKey MapKeyHostKey(MapKey key);

// The keys a platform offers, in menu order. macOS reports Caps Lock only as
// its lock state changing, a press when it locks and a release when it
// unlocks, so a tap is not a press and release there and Caps Lock is not
// offered.
std::vector<MapKey> AvailableMapKeys(bool mac);
// The default: right Command on a Mac, as it always was. Elsewhere right Alt,
// in the same place beside the space bar under the right thumb, which every
// laptop keyboard has, including those (as the Dell XPS 13 9315's) without a
// right Super key. Caps Lock is offered but not the default: the compositor
// owns its lock state, so a tap would also toggle capitals in pages.
MapKey DefaultMapKey(bool mac);

// The modifier state the toolkit reports with a key edge.
struct ModifierFlags {
  bool command = false, alt = false, control = false, shift = false;
};

// Classifies each key edge for CommandTap: whether it is the Map key, and
// whether another modifier is held with it. The Map key's own modifier flag
// is not a chord (the toolkit sets it on the Map key's own press); a second
// key of the same family is, because this tracks which modifier keys are
// held. Flags still cover modifiers held before the host saw their press.
class MapKeyChords {
 public:
  struct Edge {
    bool map_key = false;
    bool other_modifier = false;
  };
  Edge Observe(MapKey map_key, HostKey key, bool pressed, ModifierFlags flags);
  // Forget held keys, as on deactivation.
  void Reset() { held_ = {}; }

 private:
  std::array<bool, kHostKeyCount> held_{};
};

enum class CommandSide { kLeft, kRight };

// One instance belongs to one physical input host. Native adapters supply the
// original event's monotonic timestamp in microseconds, preserved on redispatch.
// A positive timestamp must advance for each distinct edge of the same key and
// phase. Other keys/phases can share it. Zero/negative means no native identity
// (e.g. synthetic input), which passes through without changing native history.
//
// This is identity filtering, with no delay, clock reads or debounce interval.
// Keep it across activation changes: an old event must not become fresh when
// the host regains focus. Gesture cancellation remains the input reducer's job.
// It filters every classified key, so the Map key, whichever it is, and the
// modifiers that make its chords are each seen once.
class CommandDeliveryFilter {
 public:
  bool Accept(HostKey key, bool pressed, std::int64_t native_timestamp_us);
  // The left and right Command keys.
  bool Accept(CommandSide side, bool pressed, std::int64_t native_timestamp_us);

 private:
  std::array<std::array<std::int64_t, 2>, kHostKeyCount> latest_{};
};

}  // namespace holodesk::canvas
#endif
