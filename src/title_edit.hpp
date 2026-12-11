// SPDX-License-Identifier: MIT
// A single-line UTF-8 text editor for renaming a group in its title bar. Std only, host-tested.
//
// Supports typing, Backspace/Delete, Left/Right/Home/End, select-all (typing replaces it,
// Backspace/Delete clears it) and a cap of 64 code points. It does not cluster graphemes (a
// combining accent is its own caret step) and has no compose or IME support: plain typing only.
#pragma once

#include <cstddef>
#include <string>
#include <string_view>

namespace omarchy::canvas {

class TitleEdit {
 public:
  static constexpr std::size_t kMaxCodePoints = 64;

  // Takes the stored title as-is: it is not validated, trimmed or capped.
  explicit TitleEdit(std::string_view current) : original_(current), text_(current) {
    caret_ = text_.size();
  }

  const std::string& original() const { return original_; }
  const std::string& text() const { return text_; }
  std::size_t caret() const { return caret_; }  // byte offset, always on a code-point boundary
  std::string_view textBeforeCaret() const { return std::string_view(text_).substr(0, caret_); }
  bool allSelected() const { return all_; }

  // Appends the valid, printable code points of `utf8` at the caret (replacing the selection),
  // stopping at the cap. Invalid bytes, control characters and newlines are dropped.
  void insert(std::string_view utf8) {
    const std::size_t have = all_ ? 0 : countCodePoints(text_);
    std::size_t count = have;
    std::string add;
    for (std::size_t i = 0; i < utf8.size() && count < kMaxCodePoints;) {
      const std::size_t len = validLength(utf8, i);
      if (len == 0) {
        ++i;
        continue;
      }
      if (printable(utf8.substr(i, len))) {
        add.append(utf8.substr(i, len));
        ++count;
      }
      i += len;
    }
    if (add.empty()) return;  // nothing usable typed: leave the text and selection alone
    if (all_) {
      text_.clear();
      caret_ = 0;
      all_ = false;
    }
    text_.insert(caret_, add);
    caret_ += add.size();
  }

  void backspace() {
    if (clearSelection() || caret_ == 0) return;
    const std::size_t from = prev(caret_);
    text_.erase(from, caret_ - from);
    caret_ = from;
  }
  void del() {
    if (clearSelection() || caret_ == text_.size()) return;
    text_.erase(caret_, next(caret_) - caret_);
  }
  void left() { move(all_ || caret_ == 0 ? 0 : prev(caret_)); }
  void right() { move(all_ || caret_ == text_.size() ? text_.size() : next(caret_)); }
  void home() { move(0); }
  void end() { move(text_.size()); }
  void selectAll() { all_ = true; }

  // The text with surrounding whitespace trimmed; empty means "untitled".
  std::string commit() const {
    constexpr std::string_view kSpace = " \t\r\n";
    const std::size_t a = text_.find_first_not_of(kSpace);
    if (a == std::string::npos) return {};
    return text_.substr(a, text_.find_last_not_of(kSpace) - a + 1);
  }

 private:
  static bool isCont(unsigned char c) { return (c & 0xC0) == 0x80; }

  // False for ASCII controls (including newline and tab), C1 controls and U+2028/U+2029.
  static bool printable(std::string_view cp) {
    const unsigned char c = static_cast<unsigned char>(cp[0]);
    if (cp.size() == 1) return c >= 0x20 && c != 0x7f;
    const unsigned char c1 = static_cast<unsigned char>(cp[1]);
    if (c == 0xC2 && c1 <= 0x9F) return false;
    return !(c == 0xE2 && c1 == 0x80 && (static_cast<unsigned char>(cp[2]) & 0xFE) == 0xA8);
  }

  static std::size_t countCodePoints(const std::string& s) {
    std::size_t n = 0;
    for (unsigned char c : s) n += !isCont(c);
    return n;
  }

  // Byte length of the well-formed code point at s[i] (no overlongs, surrogates or > U+10FFFF),
  // or 0 if the bytes there are not one.
  static std::size_t validLength(std::string_view s, std::size_t i) {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    std::size_t len = c < 0x80 ? 1 : (c >= 0xC2 && c <= 0xDF) ? 2 : (c >> 4) == 0xE ? 3
                    : (c >= 0xF0 && c <= 0xF4)               ? 4 : 0;
    if (len == 0 || i + len > s.size()) return 0;
    for (std::size_t k = 1; k < len; ++k) {
      if (!isCont(static_cast<unsigned char>(s[i + k]))) return 0;
    }
    const unsigned char c1 = len > 1 ? static_cast<unsigned char>(s[i + 1]) : 0;
    if (c == 0xE0 && c1 < 0xA0) return 0;   // overlong
    if (c == 0xED && c1 >= 0xA0) return 0;  // surrogate
    if (c == 0xF0 && c1 < 0x90) return 0;   // overlong
    if (c == 0xF4 && c1 >= 0x90) return 0;  // above U+10FFFF
    return len;
  }

  std::size_t prev(std::size_t at) const {
    do --at; while (at > 0 && isCont(static_cast<unsigned char>(text_[at])));
    return at;
  }
  std::size_t next(std::size_t at) const {
    do ++at; while (at < text_.size() && isCont(static_cast<unsigned char>(text_[at])));
    return at;
  }
  // Any movement drops the selection; Left/Right collapse it to the start/end.
  void move(std::size_t to) {
    all_ = false;
    caret_ = to;
  }
  bool clearSelection() {
    if (!all_) return false;
    text_.clear();
    caret_ = 0;
    all_ = false;
    return true;
  }

  std::string original_, text_;
  std::size_t caret_ = 0;
  bool all_ = false;
};

// Whether an agent may name a group `title` (`tapestry-agent group-create`, `group-rename`): what
// typing it into the title bar would keep exactly, so an agent's title is one the user could have
// typed. 1 to kMaxCodePoints valid, printable code points, with no whitespace at either end.
inline bool validGroupTitle(std::string_view title) {
  if (title.empty()) return false;
  TitleEdit edit("");
  edit.insert(title);
  return edit.text() == title && edit.commit() == title;
}

}  // namespace omarchy::canvas
