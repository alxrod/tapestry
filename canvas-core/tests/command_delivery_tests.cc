#include <algorithm>
#include <array>
#include <cstdint>
#include <iostream>
#include <limits>

#include "canvas_core/canvas_engine.h"
#include "canvas_core/command_delivery.h"
#include "scene_fixture.h"

using namespace holodesk::canvas;
namespace {
int checks = 0, failures = 0;
#define CHECK(...) do { ++checks; if (!(__VA_ARGS__)) { ++failures; \
  std::cerr << __LINE__ << " " << #__VA_ARGS__ << '\n'; } } while (false)

// Exercise the real mode reducer, not a second implementation of CommandTap.
// Native events and host activation are values so replay ordering is exact.
struct Host {
  explicit Host(bool filtering = true)
      : filtered(filtering), engine(ExampleScene("two-row-desk")) {
    engine.SetViewport({0, 0, 1200, 800}, now);
    engine.Perform(Action::kFocus, now);
    CHECK(engine.layout().mode == Mode::kFocus);
  }
  void Command(CommandSide side, bool down, std::int64_t stamp,
               bool repeat = false, bool modified = false) {
    if (filtered && !delivery.Accept(side, down, stamp)) return;
    if (!active) return;
    if (side == CommandSide::kLeft) left = down;
    Key(side == CommandSide::kRight, down, repeat, modified || left);
  }
  void Key(bool right, bool down, bool repeat, bool modified) {
    const auto before = engine.layout().mode;
    engine.Key(right, down, repeat, modified, ++now);
    if (engine.layout().mode != before) ++transitions;
  }
  void Tap(std::int64_t down, std::int64_t up) {
    Command(CommandSide::kRight, true, down);
    Command(CommandSide::kRight, false, up);
  }
  void Deactivate() {
    active = false;
    left = false;
    engine.Deactivate(++now);
  }
  bool filtered, active = true, left = false;
  int transitions = 0;
  double now = 1000;
  CommandDeliveryFilter delivery;
  CanvasEngine engine;
};

void OriginalFailureAndAllValidDuplicateOrders() {
  // The ordinary Mac app's failing delivery order: a complete native tap is
  // replayed after its first release. The old reducer really toggles twice.
  Host old(false);
  old.Tap(52415652, 52525126);
  old.Tap(52415652, 52525126);
  CHECK(old.transitions == 2 && old.engine.layout().mode == Mode::kFocus);

  // Interleave two deliveries of each original pair in every order that keeps
  // each delivery's press before its release. Covers both DUDU and DDUU.
  std::array<int, 4> order{0, 1, 2, 3};
  int valid_orders = 0;
  do {
    auto at = [&](int edge) { return std::find(order.begin(), order.end(), edge); };
    if (at(0) > at(1) || at(2) > at(3)) continue;
    ++valid_orders;
    Host host;
    for (int edge : order) {
      const bool down = edge % 2 == 0;
      host.Command(CommandSide::kRight, down, down ? 52415652 : 52525126);
    }
    CHECK(host.transitions == 1 && host.engine.layout().mode == Mode::kMap);
  } while (std::next_permutation(order.begin(), order.end()));
  CHECK(valid_orders == 6);
}

void DistinctRapidTapsAndAbsentIdentity() {
  Host rapid;
  // One microsecond between distinct edges, even zero elapsed between phases:
  // identity filtering must not impose a minimum tap interval.
  rapid.Tap(100, 100);
  rapid.Tap(101, 101);
  CHECK(rapid.transitions == 2 && rapid.engine.layout().mode == Mode::kFocus);
  rapid.Tap(102, 103);
  CHECK(rapid.transitions == 3 && rapid.engine.layout().mode == Mode::kMap);

  Host synthetic;
  synthetic.Tap(0, 0);
  synthetic.Tap(0, 0);
  synthetic.Tap(-1, -1);
  CHECK(synthetic.transitions == 3);
  synthetic.Tap(100, 101);
  synthetic.Tap(100, 101);
  CHECK(synthetic.transitions == 4);
  synthetic.Tap(0, 0);
  synthetic.Tap(100, 101);  // Missing identity must not reset native history.
  CHECK(synthetic.transitions == 5);
}

void ChordsRepeatsAndSideState() {
  Host both;
  both.Command(CommandSide::kLeft, true, 100);
  both.Command(CommandSide::kRight, true, 100);
  both.Command(CommandSide::kRight, false, 101);
  both.Command(CommandSide::kLeft, false, 101);
  CHECK(both.transitions == 0);
  both.Tap(102, 103);
  CHECK(both.transitions == 1);

  Host stale_left_release;
  stale_left_release.Command(CommandSide::kLeft, true, 100);
  stale_left_release.Command(CommandSide::kLeft, false, 101);
  stale_left_release.Command(CommandSide::kLeft, true, 200);
  stale_left_release.Command(CommandSide::kLeft, false, 101);
  stale_left_release.Tap(201, 202);
  CHECK(stale_left_release.left && stale_left_release.transitions == 0);
  stale_left_release.Command(CommandSide::kLeft, false, 203);
  stale_left_release.Tap(204, 205);
  CHECK(stale_left_release.transitions == 1);

  Host ordinary_key;
  ordinary_key.Command(CommandSide::kRight, true, 100);
  ordinary_key.Key(false, true, false, false);
  ordinary_key.Key(false, false, false, false);
  ordinary_key.Command(CommandSide::kRight, false, 101);
  ordinary_key.Tap(100, 101);  // Replay must not revive the cancelled tap.
  CHECK(ordinary_key.transitions == 0);

  for (bool repeat : {false, true}) {
    Host modified;
    modified.Command(CommandSide::kRight, true, 100, false, true);
    modified.Command(CommandSide::kRight, true, 101, true);
    modified.Command(CommandSide::kRight, false, 102, repeat);
    CHECK(modified.transitions == 0);
  }
  Host repeat;
  repeat.Command(CommandSide::kRight, true, 100, true);
  repeat.Command(CommandSide::kRight, false, 101);
  CHECK(repeat.transitions == 0);
  repeat.Command(CommandSide::kRight, true, 200);
  repeat.Command(CommandSide::kRight, true, 201, true);
  repeat.Command(CommandSide::kRight, false, 202);
  CHECK(repeat.transitions == 1);
}

void ActivationCancellationKeepsDeliveryHistory() {
  Host host;
  host.Command(CommandSide::kRight, true, 100);
  host.Deactivate();
  host.Command(CommandSide::kRight, false, 101);  // Seen while inactive.
  host.active = true;
  host.Tap(100, 101);
  CHECK(host.transitions == 0);
  host.Tap(102, 103);
  CHECK(host.transitions == 1);

  Host released_after_activation;
  released_after_activation.Command(CommandSide::kRight, true, 100);
  released_after_activation.Deactivate();
  released_after_activation.active = true;
  released_after_activation.Command(CommandSide::kRight, false, 101);
  CHECK(released_after_activation.transitions == 0);
}

void IdentityBoundsAndIndependentHistories() {
  CommandDeliveryFilter delivery;
  CHECK(!delivery.Accept(static_cast<CommandSide>(-1), true, 0));
  CHECK(!delivery.Accept(static_cast<CommandSide>(2), false, 1));
  for (auto side : {CommandSide::kLeft, CommandSide::kRight}) {
    for (bool down : {false, true}) {
      CHECK(delivery.Accept(side, down, 1));
      CHECK(!delivery.Accept(side, down, 1));
      CHECK(delivery.Accept(side, down, 500));
      CHECK(!delivery.Accept(side, down, 2));
      CHECK(delivery.Accept(side, down, 0));
      CHECK(delivery.Accept(side, down, -1));
      CHECK(!delivery.Accept(side, down, 500));
      CHECK(delivery.Accept(side, down, std::numeric_limits<std::int64_t>::max()));
      CHECK(!delivery.Accept(side, down, std::numeric_limits<std::int64_t>::max()));
    }
  }
  // No cache capacity or replay expiry: an older original pair stays stale
  // after a long stream of legitimate native events.
  Host many;
  for (std::int64_t i = 1; i <= 1000; ++i) {
    many.Tap(i, i);
    many.Tap(1, 1);
  }
  CHECK(many.transitions == 1000 && many.engine.layout().mode == Mode::kFocus);
}

// The configurable Map key: the adapter's path, as the canvas host runs it.
// Each physical edge passes the delivery filter, then the chord tracker, then
// the real reducer.
struct KeyHost {
  explicit KeyHost(MapKey key) : map_key(key), engine(ExampleScene("two-row-desk")) {
    engine.SetViewport({0, 0, 1200, 800}, now);
    engine.Perform(Action::kFocus, now);
  }
  void Edge(HostKey key, bool down, std::int64_t stamp, ModifierFlags flags = {},
            bool repeat = false) {
    if (key != HostKey::kOther && !delivery.Accept(key, down, stamp)) return;
    const auto edge = chords.Observe(map_key, key, down, flags);
    const auto before = engine.layout().mode;
    engine.Key(edge.map_key, down, repeat, edge.other_modifier, ++now);
    if (engine.layout().mode != before) ++transitions;
  }
  // A lone tap; a modifier key's toolkit flag is set on its own press.
  void Tap(std::int64_t down, std::int64_t up) {
    const HostKey key = MapKeyHostKey(map_key);
    Edge(key, true, down, OwnFlag(key));
    Edge(key, false, up);
  }
  static ModifierFlags OwnFlag(HostKey key) {
    ModifierFlags flags;
    flags.command = key == HostKey::kLeftCommand || key == HostKey::kRightCommand;
    flags.alt = key == HostKey::kLeftAlt || key == HostKey::kRightAlt;
    flags.control = key == HostKey::kLeftControl || key == HostKey::kRightControl;
    return flags;
  }
  MapKey map_key;
  int transitions = 0;
  double now = 1000;
  CommandDeliveryFilter delivery;
  MapKeyChords chords;
  CanvasEngine engine;
};

void MapKeyIdentitiesAndPlatformChoices() {
  for (const MapKey key : AvailableMapKeys(false)) {
    CHECK(MapKeyFromId(MapKeyId(key)) == key);
    CHECK(MapKeyHostKey(key) != HostKey::kOther);
  }
  CHECK(AvailableMapKeys(false).size() == 5);
  CHECK(AvailableMapKeys(false).front() == MapKey::kRightCommand);
  CHECK(MapKeyId(MapKey::kCapsLock) == "caps-lock");
  CHECK(MapKeyId(MapKey::kRightControl) == "right-control");
  CHECK(!MapKeyFromId("Right-Command") && !MapKeyFromId("") &&
        !MapKeyFromId("escape"));
  // macOS sends Caps Lock as lock-state changes, never a tap.
  const auto mac = AvailableMapKeys(true);
  CHECK(mac.size() == 4 && std::ranges::find(mac, MapKey::kCapsLock) == mac.end());
  CHECK(DefaultMapKey(true) == MapKey::kRightCommand);
  CHECK(DefaultMapKey(false) == MapKey::kRightAlt);
}

void EveryMapKeyTogglesAloneAndNeverInAChord() {
  for (const MapKey key : AvailableMapKeys(false)) {
    const HostKey own = MapKeyHostKey(key);
    KeyHost tap(key);
    tap.Tap(100, 101);
    CHECK(tap.transitions == 1 && tap.engine.layout().mode == Mode::kMap);
    tap.Tap(102, 103);
    CHECK(tap.transitions == 2 && tap.engine.layout().mode == Mode::kFocus);

    // Every other key cancels the tap, and is only ever kOther.
    KeyHost typed(key);
    typed.Edge(own, true, 100, KeyHost::OwnFlag(own));
    typed.Edge(HostKey::kOther, true, 0);
    typed.Edge(HostKey::kOther, false, 0);
    typed.Edge(own, false, 101);
    CHECK(typed.transitions == 0);

    // Shift held from before the host saw it, by its flag alone.
    KeyHost shifted(key);
    ModifierFlags shift = KeyHost::OwnFlag(own);
    shift.shift = true;
    shifted.Edge(own, true, 100, shift);
    shifted.Edge(own, false, 101);
    CHECK(shifted.transitions == 0);

    // The other key of the Map key's family held under it is a chord, though
    // its flag is the Map key's own.
    const HostKey sibling = own == HostKey::kRightCommand ? HostKey::kLeftCommand
                          : own == HostKey::kLeftCommand  ? HostKey::kRightCommand
                          : own == HostKey::kRightAlt     ? HostKey::kLeftAlt
                          : own == HostKey::kRightControl ? HostKey::kLeftControl
                                                          : HostKey::kLeftShift;
    KeyHost both(key);
    both.Edge(sibling, true, 100, KeyHost::OwnFlag(sibling));
    both.Edge(own, true, 101, KeyHost::OwnFlag(own));
    both.Edge(own, false, 102);
    both.Edge(sibling, false, 103);
    CHECK(both.transitions == 0);
    both.Tap(104, 105);
    CHECK(both.transitions == 1);

    // Right Command is no longer special when it is not the Map key.
    if (key != MapKey::kRightCommand) {
      KeyHost command(key);
      command.Edge(HostKey::kRightCommand, true, 100, KeyHost::OwnFlag(HostKey::kRightCommand));
      command.Edge(HostKey::kRightCommand, false, 101);
      CHECK(command.transitions == 0);
    }

    // A replayed original tap toggles once, whichever key it is.
    KeyHost replayed(key);
    replayed.Tap(52415652, 52525126);
    replayed.Tap(52415652, 52525126);
    CHECK(replayed.transitions == 1);

    // A deactivation forgets held keys: a release lost while inactive does
    // not block the next tap.
    KeyHost lost(key);
    lost.Edge(sibling, true, 100, KeyHost::OwnFlag(sibling));
    lost.chords.Reset();
    lost.Tap(200, 201);
    CHECK(lost.transitions == 1);
  }
}

void CommandSidesAreTheCommandKeys() {
  CommandDeliveryFilter delivery;
  CHECK(delivery.Accept(CommandSide::kRight, true, 10));
  CHECK(!delivery.Accept(HostKey::kRightCommand, true, 10));
  CHECK(delivery.Accept(HostKey::kLeftCommand, true, 10));
  CHECK(!delivery.Accept(CommandSide::kLeft, true, 10));
  // Keys keep independent histories; other keys are never filtered here.
  CHECK(delivery.Accept(HostKey::kCapsLock, true, 10));
  CHECK(!delivery.Accept(HostKey::kOther, true, 11));
  CHECK(!delivery.Accept(static_cast<HostKey>(kHostKeyCount), true, 12));
}
}  // namespace

int main() {
  OriginalFailureAndAllValidDuplicateOrders();
  DistinctRapidTapsAndAbsentIdentity();
  ChordsRepeatsAndSideState();
  ActivationCancellationKeepsDeliveryHistory();
  IdentityBoundsAndIndependentHistories();
  MapKeyIdentitiesAndPlatformChoices();
  EveryMapKeyTogglesAloneAndNeverInAChord();
  CommandSidesAreTheCommandKeys();
  std::cout << checks << " Command delivery checks, " << failures << " failures\n";
  return failures ? 1 : 0;
}
