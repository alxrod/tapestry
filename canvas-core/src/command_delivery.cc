#include "canvas_core/command_delivery.h"

namespace holodesk::canvas {
namespace {
constexpr std::array<MapKey, 5> kAllMapKeys = {
    MapKey::kRightCommand, MapKey::kLeftCommand, MapKey::kRightAlt,
    MapKey::kRightControl, MapKey::kCapsLock};
// The family a modifier key's flag reports, or nothing for Caps Lock and
// other keys.
enum class Family { kNone, kCommand, kAlt, kControl, kShift };
Family FamilyOf(HostKey key) {
  switch (key) {
    case HostKey::kLeftCommand:
    case HostKey::kRightCommand:
      return Family::kCommand;
    case HostKey::kLeftAlt:
    case HostKey::kRightAlt:
      return Family::kAlt;
    case HostKey::kLeftControl:
    case HostKey::kRightControl:
      return Family::kControl;
    case HostKey::kLeftShift:
    case HostKey::kRightShift:
      return Family::kShift;
    default:
      return Family::kNone;
  }
}
std::optional<std::size_t> IndexOf(HostKey key) {
  const auto index = static_cast<std::size_t>(key);
  if (index >= kHostKeyCount) return std::nullopt;
  return index;
}
}  // namespace

std::string_view MapKeyId(MapKey key) {
  switch (key) {
    case MapKey::kRightCommand:
      return "right-command";
    case MapKey::kLeftCommand:
      return "left-command";
    case MapKey::kRightAlt:
      return "right-alt";
    case MapKey::kRightControl:
      return "right-control";
    case MapKey::kCapsLock:
      return "caps-lock";
  }
  return {};
}

std::optional<MapKey> MapKeyFromId(std::string_view id) {
  for (const MapKey key : kAllMapKeys)
    if (id == MapKeyId(key)) return key;
  return std::nullopt;
}

HostKey MapKeyHostKey(MapKey key) {
  switch (key) {
    case MapKey::kRightCommand:
      return HostKey::kRightCommand;
    case MapKey::kLeftCommand:
      return HostKey::kLeftCommand;
    case MapKey::kRightAlt:
      return HostKey::kRightAlt;
    case MapKey::kRightControl:
      return HostKey::kRightControl;
    case MapKey::kCapsLock:
      return HostKey::kCapsLock;
  }
  return HostKey::kOther;
}

std::vector<MapKey> AvailableMapKeys(bool mac) {
  std::vector<MapKey> keys(kAllMapKeys.begin(), kAllMapKeys.end());
  if (mac) std::erase(keys, MapKey::kCapsLock);
  return keys;
}

MapKey DefaultMapKey(bool mac) {
  return mac ? MapKey::kRightCommand : MapKey::kRightAlt;
}

MapKeyChords::Edge MapKeyChords::Observe(MapKey map_key, HostKey key,
                                         bool pressed, ModifierFlags flags) {
  const HostKey own = MapKeyHostKey(map_key);
  if (const auto index = IndexOf(key); index && key != HostKey::kOther &&
                                       key != HostKey::kCapsLock)
    held_[*index] = pressed;
  Edge edge{key == own, false};
  const Family family = FamilyOf(own);
  edge.other_modifier = (flags.command && family != Family::kCommand) ||
                        (flags.alt && family != Family::kAlt) ||
                        (flags.control && family != Family::kControl) ||
                        (flags.shift && family != Family::kShift);
  for (std::size_t i = 0; i < kHostKeyCount; ++i)
    if (held_[i] && static_cast<HostKey>(i) != own &&
        static_cast<HostKey>(i) != key)
      edge.other_modifier = true;
  return edge;
}

bool CommandDeliveryFilter::Accept(HostKey key, bool pressed,
                                   std::int64_t native_timestamp_us) {
  const auto index = IndexOf(key);
  if (!index || key == HostKey::kOther) return false;
  if (native_timestamp_us <= 0) return true;
  auto& latest = latest_[*index][pressed ? 1 : 0];
  if (native_timestamp_us <= latest) return false;
  latest = native_timestamp_us;
  return true;
}

bool CommandDeliveryFilter::Accept(CommandSide side, bool pressed,
                                   std::int64_t native_timestamp_us) {
  switch (side) {
    case CommandSide::kLeft:
      return Accept(HostKey::kLeftCommand, pressed, native_timestamp_us);
    case CommandSide::kRight:
      return Accept(HostKey::kRightCommand, pressed, native_timestamp_us);
  }
  return false;
}

}  // namespace holodesk::canvas
