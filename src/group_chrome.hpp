// SPDX-License-Identifier: MIT
// Window groups in the Map: the decisions behind drawing a group's card and typing its title that
// don't need Hyprland, so tests/plugin_core_tests.cc can drive them. render_chrome.cpp draws the
// card (renderGroupCard), input.cpp routes keys to the title and repeats held ones.
//
//   - the card's body and where each member's thumbnail goes in it (group_thumbs.hpp lays them out);
//   - a group among the members, drawn as a small group card with its own members inside it;
//   - the blend that carries cards into a new group's or a joined group's card;
//   - the typed title: how far it scrolls so the caret stays in view, and where the caret goes;
//   - which editing action a key is, and whether holding it repeats;
//   - the first letter an off-screen group's edge marker shows.
#pragma once

#include "canvas_core/layout_types.h"
#include "canvas_groups.hpp"
#include "group_thumbs.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace omarchy::canvas {

// ---- The card's body ------------------------------------------------------------------------

// The body is see-through: what lies behind the card (the ground, the wallpaper, other cards) is
// blurred, and over it lies the colour the body had when it was opaque, the theme's background
// tinted with this share of the title bar's, at kGroupBodyOpacity. A group inside it is the same
// tint over the card's already blurred body, so it reads a shade deeper than the card.
inline constexpr double kGroupBodyTitleShare = 0.45;
inline constexpr double kGroupBodyOpacity = 0.6;

// The body's tint (RGBA, alpha in the low byte) for a theme's background `bg` and title bar `bar`;
// their own alphas are ignored.
inline uint32_t groupBodyTint(uint32_t bg, uint32_t bar) {
  const auto channel = [&](int shift) {
    const double a = static_cast<double>((bg >> shift) & 0xFFu);
    const double b = static_cast<double>((bar >> shift) & 0xFFu);
    return static_cast<uint32_t>(std::lround(a + (b - a) * kGroupBodyTitleShare)) << shift;
  };
  return channel(24) | channel(16) | channel(8) | static_cast<uint32_t>(std::lround(255.0 * kGroupBodyOpacity));
}

// The thumbnails keep this far inside the card's body (below its title bar), and this far apart.
inline constexpr double kGroupBodyPadDip = 10.0;
inline constexpr double kGroupThumbGapDip = 8.0;

// Where a group card's members are drawn: its content below the title bar, less the padding.
inline holodesk::canvas::Bounds groupBodyRect(const holodesk::canvas::PresentedCard& card) {
  const auto& c = card.hits.content;
  const double pad = std::min({kGroupBodyPadDip, std::max(0.0, c.width / 4.0), std::max(0.0, c.height / 4.0)});
  return {c.x + pad, c.y + pad, std::max(0.0, c.width - 2.0 * pad), std::max(0.0, c.height - 2.0 * pad)};
}

// The member thumbnails of a group whose own Map holds cards at `member_bounds` (world units, in
// its cards' order), on a card whose body is `body` (monitor-local logical px): one rect each.
inline std::vector<holodesk::canvas::Bounds> groupThumbRects(
    const std::vector<holodesk::canvas::Bounds>& member_bounds, const holodesk::canvas::Bounds& body) {
  return layoutGroupThumbnails(member_bounds, body, kGroupThumbGapDip);
}

// ---- A group inside a group -----------------------------------------------------------------

// A group among a card's members is drawn as a small group card: a title strip, and below it its
// own members' thumbnails, laid out as its own Map has them, groups inside it drawn the same way in
// turn. The recursion stops at a thumbnail whose shorter side is under kNestedMinThumbDip (its
// members would be specks): that one shows only its outline, and its title if the title fits. It
// also stops kNestedMaxDepth levels below the card, whatever the room, as a safety limit.
inline constexpr double kNestedMinThumbDip = 24.0;
inline constexpr int kNestedMaxDepth = 4;
// The title strip: this share of the thumbnail's height, at most kNestedMaxTitleDip; its text only
// once the strip (or a closed thumbnail) is kNestedMinTitleDip tall.
inline constexpr double kNestedTitleShare = 0.16;
inline constexpr double kNestedMaxTitleDip = 20.0;
inline constexpr double kNestedMinTitleDip = 9.0;
// The card's own title bar, which the strip is a scaled-down copy of (chrome_layout.hpp's
// kOmarchyTitleHeightDip): the body's padding and the thumbnails' gap shrink with it.
inline constexpr double kGroupTitleBarDip = 30.0;

struct NestedGroupShape {
  holodesk::canvas::Bounds strip;  // the title strip along its top (open thumbnails only)
  holodesk::canvas::Bounds title;  // where its title goes; empty when there is no room for it
  int title_pt = 0;
  holodesk::canvas::Bounds body;   // where its members go (open thumbnails only)
  double gap = 0;                  // between its members' thumbnails
  // How far it is scaled down from a group card: its strip over the card's title bar. Its corners,
  // and those of its members' thumbnails, are the card's radius times this.
  double scale = 1;
  bool open = false;               // its members are drawn inside it
};

// How a group's thumbnail at `rect` is drawn, `depth` levels below the card (1: a member of the
// card's own group).
inline NestedGroupShape nestedGroupShape(const holodesk::canvas::Bounds& rect, int depth) {
  NestedGroupShape s;
  if (rect.width <= 0.0 || rect.height <= 0.0) return s;
  const auto pt_for = [](double h) { return std::clamp(static_cast<int>(h * 0.5), 6, 10); };
  const double strip = std::min(kNestedMaxTitleDip, rect.height * kNestedTitleShare);
  const double scale = strip / kGroupTitleBarDip;
  s.scale = scale;
  if (depth >= kNestedMaxDepth || std::min(rect.width, rect.height) < kNestedMinThumbDip) {
    // Closed: the outline, and the title across it if it fits.
    if (rect.height >= kNestedMinTitleDip && rect.width >= 2 * kNestedMinTitleDip) {
      s.title = {rect.x + 2, rect.y + 1, rect.width - 4, rect.height - 2};
      s.title_pt = pt_for(std::min(rect.height, kNestedMaxTitleDip));
    }
    return s;
  }
  const double pad = std::max(1.0, kGroupBodyPadDip * scale);
  s.strip = {rect.x, rect.y, rect.width, strip};
  if (strip >= kNestedMinTitleDip) {
    s.title = {rect.x + pad, rect.y, std::max(0.0, rect.width - 2 * pad), strip};
    s.title_pt = pt_for(strip);
  }
  s.body = {rect.x + pad, rect.y + strip + pad, rect.width - 2 * pad, rect.height - strip - 2 * pad};
  s.gap = std::max(1.0, kGroupThumbGapDip * scale);
  s.open = s.body.width > 0.0 && s.body.height > 0.0;
  if (!s.open) s.body = {};
  return s;
}

// One thumbnail to draw inside a group's card, in drawing order: a thumbnail comes before the
// members drawn inside it.
struct ThumbDraw {
  holodesk::canvas::Id item = 0;  // a window, or a group's card
  holodesk::canvas::Bounds rect;
  holodesk::canvas::Bounds clip;  // kept inside: the body it is drawn in, inside its parents'
  int depth = 1;
  NestedGroupShape group;         // a group's: how it is drawn
  // Its corners are the card's radius times this: a group's own shape's scale; a window's, that of
  // the group it is drawn in.
  double corner_scale = 1;
};

// `members_of(group)` gives the group's own Map's cards: each card's top item and its bounds, in
// its cards' order (std::vector<std::pair<Id, Bounds>>).
template <class MembersOf>
void planNestedGroup(GroupId group, const holodesk::canvas::Bounds& rect, const holodesk::canvas::Bounds& clip,
                     int depth, MembersOf& members_of, std::vector<ThumbDraw>& out) {
  ThumbDraw d{groupCardId(group), rect, clip, depth, nestedGroupShape(rect, depth)};
  d.corner_scale = d.group.scale;
  out.push_back(d);
  if (!d.group.open) return;
  const auto members = members_of(group);
  std::vector<holodesk::canvas::Bounds> bounds;
  for (const auto& m : members) bounds.push_back(m.second);
  const auto rects = layoutGroupThumbnails(bounds, d.group.body, d.group.gap);
  const double x0 = std::max(d.group.body.x, clip.x), y0 = std::max(d.group.body.y, clip.y);
  const holodesk::canvas::Bounds inner{x0, y0, std::max(0.0, std::min(d.group.body.right(), clip.right()) - x0),
                                       std::max(0.0, std::min(d.group.body.bottom(), clip.bottom()) - y0)};
  if (inner.width <= 0.0 || inner.height <= 0.0) return;  // its body is clipped away: nothing in it shows
  for (std::size_t i = 0; i < members.size(); ++i) {
    if (isGroupCard(members[i].first))
      planNestedGroup(groupOfCard(members[i].first), rects[i], inner, depth + 1, members_of, out);
    else
      out.push_back({members[i].first, rects[i], inner, depth + 1, {}, d.group.scale});
  }
}

// What a group's thumbnail at `rect` (a member of a card, depth 1) draws, itself first.
template <class MembersOf>
std::vector<ThumbDraw> planNestedGroupThumb(GroupId group, const holodesk::canvas::Bounds& rect,
                                            const holodesk::canvas::Bounds& clip, MembersOf&& members_of) {
  std::vector<ThumbDraw> out;
  planNestedGroup(group, rect, clip, 1, members_of, out);
  return out;
}

// ---- Cards blending into a group ------------------------------------------------------------

// How long a card takes to shrink from where it was in the Map into its thumbnail on the group's
// card, as a group is made of it or it joins one. Short: it says where the card went without
// holding up the next action.
inline constexpr double kGroupBlendMs = 200.0;

// The cards on their way into a group's card on one workspace's Map: for each item (a window, or
// a group's card) the rect it was drawn at in the Map (monitor-local) and when it set off. The
// input path records them just before the group op; the group's card draws each member from there
// towards its thumbnail until kGroupBlendMs has passed.
class GroupBlend {
 public:
  void record(holodesk::canvas::Id item, holodesk::canvas::Bounds from, double now) { entries_[item] = {from, now}; }

  // Where `item` is drawn now on its way to `to`; `to` itself once it has arrived (or never set off).
  holodesk::canvas::Bounds at(holodesk::canvas::Id item, const holodesk::canvas::Bounds& to, double now) const {
    const auto it = entries_.find(item);
    if (it == entries_.end()) return to;
    const double t = (now - it->second.start) / kGroupBlendMs;
    if (!(t >= 0.0) || t >= 1.0) return to;
    return blend(it->second.from, to, t);
  }
  // Whether `item` is on its way: drawn unclipped by the group's body then.
  bool moving(holodesk::canvas::Id item, double now) const {
    const auto it = entries_.find(item);
    return it != entries_.end() && now - it->second.start < kGroupBlendMs;
  }
  // Whether any card is still on its way: the Map keeps drawing frames until none is.
  bool running(double now) const {
    return std::ranges::any_of(entries_, [&](const auto& e) { return now - e.second.start < kGroupBlendMs; });
  }

  // From `from` to `to` at `t` (0 to 1) on an ease-out curve: quick off the mark, settling gently.
  static holodesk::canvas::Bounds blend(const holodesk::canvas::Bounds& from, const holodesk::canvas::Bounds& to,
                                        double t) {
    t = std::clamp(t, 0.0, 1.0);
    const double e = 1.0 - (1.0 - t) * (1.0 - t) * (1.0 - t);  // easeOutCubic
    const auto mix = [e](double a, double b) { return a + (b - a) * e; };
    return {mix(from.x, to.x), mix(from.y, to.y), mix(from.width, to.width), mix(from.height, to.height)};
  }

 private:
  struct Entry {
    holodesk::canvas::Bounds from;
    double start = 0;
  };
  std::map<holodesk::canvas::Id, Entry> entries_;
};

// ---- The typed title ------------------------------------------------------------------------

inline constexpr double kCaretWidthDip = 1.5;
// The caret's height as a share of the title bar's.
inline constexpr double kCaretHeightShare = 0.6;

// How far the typed title is shifted left in its room `area_w` wide, so the caret (after the text
// before it, `caret_w` wide) stays in view: not at all while it fits, else just enough.
inline double titleScroll(double caret_w, double area_w) {
  return std::max(0.0, caret_w + kCaretWidthDip - std::max(0.0, area_w));
}

// The caret in the title's room `area`, after `caret_w` of text drawn `scroll` to the left. Always
// inside `area` (an empty area gives an empty caret).
inline holodesk::canvas::Bounds caretRect(const holodesk::canvas::Bounds& area, double caret_w, double scroll) {
  if (area.width < kCaretWidthDip || area.height <= 0.0) return {area.x, area.y, 0.0, 0.0};
  const double h = area.height * kCaretHeightShare;
  const double x = std::clamp(area.x + caret_w - scroll, area.x, area.right() - kCaretWidthDip);
  return {x, area.y + (area.height - h) / 2.0, kCaretWidthDip, h};
}

// What a key does to the title being typed (input.cpp, from the key's keysym and the modifiers held).
enum class TitleKey : uint8_t {
  kPass,            // not the title's: the Map handles it as ever (a modifier, a media or F key)
  kCommitThenPass,  // a SUPER or Alt chord: the title is kept as typed, then the chord does its job
  kSwallow,         // taken and dropped (Tab, Up, Down, a Ctrl chord with no meaning here)
  kInsert,          // its text is typed
  kBackspace,
  kDelete,
  kLeft,
  kRight,
  kHome,
  kEnd,
  kSelectAll,  // Ctrl+A
  kCommit,     // Enter: the group is named what was typed
  kRevert,     // Esc: the title stays as it was, and the Map stays open
};

// The keysyms the title reads (xkbcommon's values, which never change).
namespace keysym {
inline constexpr uint32_t kA = 0x0061, kUpperA = 0x0041;
inline constexpr uint32_t kBackSpace = 0xff08, kTab = 0xff09, kReturn = 0xff0d, kEscape = 0xff1b;
inline constexpr uint32_t kHome = 0xff50, kLeft = 0xff51, kUp = 0xff52, kRight = 0xff53, kDown = 0xff54;
inline constexpr uint32_t kEnd = 0xff57, kDelete = 0xffff, kIsoLeftTab = 0xfe20;
inline constexpr uint32_t kKpEnter = 0xff8d, kKpHome = 0xff95, kKpLeft = 0xff96, kKpUp = 0xff97;
inline constexpr uint32_t kKpRight = 0xff98, kKpDown = 0xff99, kKpEnd = 0xff9c, kKpDelete = 0xff9f;
inline constexpr uint32_t kNumLock = 0xff7f;
inline constexpr uint32_t kPageUp = 0xff55, kPageDown = 0xff56, kInsert = 0xff63, kMenu = 0xff67;
inline constexpr uint32_t kKpPageUp = 0xff9a, kKpPageDown = 0xff9b, kKpInsert = 0xff9e;
// Shift_L .. Hyper_R (Caps_Lock among them), and the ISO level and group shifts and locks.
inline bool isModifier(uint32_t sym) {
  return (sym >= 0xffe1 && sym <= 0xffee) || (sym >= 0xfe01 && sym <= 0xfe13) || sym == kNumLock;
}
}  // namespace keysym

struct TitleKeyMods {
  bool ctrl = false;
  bool alt = false;
  bool super = false;
};

// `sym` is the key's keysym; `has_text` whether it types something (xkb's UTF-8 for it, which a
// Ctrl chord turns into a control character that TitleEdit drops).
inline TitleKey titleKeyFor(uint32_t sym, TitleKeyMods mods, bool has_text) {
  namespace k = keysym;
  if (k::isModifier(sym)) return TitleKey::kPass;
  if (mods.super || mods.alt) return TitleKey::kCommitThenPass;
  switch (sym) {
    case k::kReturn: case k::kKpEnter: return TitleKey::kCommit;
    case k::kEscape: return TitleKey::kRevert;
    case k::kBackSpace: return TitleKey::kBackspace;
    case k::kDelete: case k::kKpDelete: return TitleKey::kDelete;
    case k::kLeft: case k::kKpLeft: return TitleKey::kLeft;
    case k::kRight: case k::kKpRight: return TitleKey::kRight;
    case k::kHome: case k::kKpHome: return TitleKey::kHome;
    case k::kEnd: case k::kKpEnd: return TitleKey::kEnd;
    case k::kTab: case k::kIsoLeftTab: case k::kUp: case k::kDown: case k::kKpUp: case k::kKpDown:
    case k::kPageUp: case k::kPageDown: case k::kKpPageUp: case k::kKpPageDown:
    case k::kInsert: case k::kKpInsert: case k::kMenu:
      return TitleKey::kSwallow;
    default: break;
  }
  if (mods.ctrl) {
    if (sym == k::kA || sym == k::kUpperA) return TitleKey::kSelectAll;
    return has_text ? TitleKey::kSwallow : TitleKey::kPass;
  }
  return has_text ? TitleKey::kInsert : TitleKey::kPass;
}

// Whether holding the key repeats it: typing, deleting and moving the caret do.
inline bool titleKeyRepeats(TitleKey key) {
  return key == TitleKey::kInsert || key == TitleKey::kBackspace || key == TitleKey::kDelete ||
         key == TitleKey::kLeft || key == TitleKey::kRight;
}

// Hyprland leaves key repeat to clients, and the title is no client's, so tapestry repeats held
// keys itself: after the keyboard's repeat delay, at its rate (input:repeat_delay and
// input:repeat_rate). A rate of 0 or less turns repeat off, as it does in Hyprland. With no
// keyboard to read them from, 600 ms and 25 a second.
inline constexpr int kDefaultRepeatRate = 25;
inline constexpr int kDefaultRepeatDelayMs = 600;
struct KeyRepeatTiming {
  double delay_ms = kDefaultRepeatDelayMs;
  double interval_ms = 1000.0 / kDefaultRepeatRate;
};
struct KeyboardRepeat {
  int rate = 0;
  int delay_ms = 0;
};
// None: no repeat.
inline std::optional<KeyRepeatTiming> keyRepeatTiming(std::optional<KeyboardRepeat> keyboard) {
  if (!keyboard) return KeyRepeatTiming{};
  if (keyboard->rate <= 0) return std::nullopt;
  return KeyRepeatTiming{std::max(0.0, double(keyboard->delay_ms)), 1000.0 / keyboard->rate};
}

// The title being typed ends once its group's card is wholly out of the Map's view (`view`): the
// user can't see what they type any more. A card with no size yet (just made, growing in) inside
// the view is in it.
inline bool cardOutOfView(const holodesk::canvas::Bounds& card, const holodesk::canvas::Bounds& view) {
  return card.right() <= view.x || card.x >= view.right() || card.bottom() <= view.y || card.y >= view.bottom();
}

// ---- Edge markers ---------------------------------------------------------------------------

// What an off-screen group's edge marker shows: the first character of its title as displayed
// (an untitled group's "U"), upper-cased when it is ASCII; empty for none.
inline std::string groupMarkerLetter(std::string_view title) {
  const std::string shown = groupDisplayTitle(title);
  for (std::size_t i = 0; i < shown.size();) {
    const unsigned char c = static_cast<unsigned char>(shown[i]);
    if (c < 0x80) {
      if (std::isgraph(c)) return std::string(1, static_cast<char>(std::toupper(c)));
      ++i;
      continue;
    }
    std::size_t len = (c >> 5) == 0x6 ? 2 : (c >> 4) == 0xE ? 3 : (c >> 3) == 0x1E ? 4 : 1;
    if (i + len > shown.size()) return {};
    if (len > 1) return shown.substr(i, len);
    ++i;  // a stray continuation byte
  }
  return {};
}

}  // namespace omarchy::canvas
