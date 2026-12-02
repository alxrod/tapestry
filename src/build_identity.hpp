// SPDX-License-Identifier: MIT
// ELF GNU Build-ID parser & /proc/self/exe verifier (R7').
#pragma once

#include <cstdint>
#include <cstring>
#include <fstream>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace omarchy::canvas {

namespace detail {

inline uint16_t readU16Le(std::span<const uint8_t> buf, size_t off) noexcept {
  return static_cast<uint16_t>(buf[off]) | (static_cast<uint16_t>(buf[off + 1]) << 8);
}

inline uint32_t readU32Le(std::span<const uint8_t> buf, size_t off) noexcept {
  return static_cast<uint32_t>(buf[off]) | (static_cast<uint32_t>(buf[off + 1]) << 8) |
         (static_cast<uint32_t>(buf[off + 2]) << 16) | (static_cast<uint32_t>(buf[off + 3]) << 24);
}

inline uint64_t readU64Le(std::span<const uint8_t> buf, size_t off) noexcept {
  return static_cast<uint64_t>(readU32Le(buf, off)) |
         (static_cast<uint64_t>(readU32Le(buf, off + 4)) << 32);
}

inline size_t align4(size_t n) noexcept { return (n + 3u) & ~size_t(3u); }

inline std::string toLowerHex(std::span<const uint8_t> bytes) {
  static constexpr char kHex[] = "0123456789abcdef";
  std::string out;
  out.reserve(bytes.size() * 2);
  for (uint8_t b : bytes) {
    out.push_back(kHex[b >> 4]);
    out.push_back(kHex[b & 0x0Fu]);
  }
  return out;
}

inline std::optional<std::string> scanNoteSegment(std::span<const uint8_t> seg) {
  constexpr uint32_t kNtGnuBuildId = 3;
  size_t off = 0;
  while (off + 12 <= seg.size()) {
    const uint32_t namesz = readU32Le(seg, off);
    const uint32_t descsz = readU32Le(seg, off + 4);
    const uint32_t type = readU32Le(seg, off + 8);
    off += 12;
    const size_t name_aligned = align4(namesz);
    const size_t desc_aligned = align4(descsz);
    if (name_aligned > seg.size() - off) break;
    const auto name_span = seg.subspan(off, namesz);
    off += name_aligned;
    if (desc_aligned > seg.size() - off) break;
    const auto desc_span = seg.subspan(off, descsz);
    off += desc_aligned;
    if (type == kNtGnuBuildId && namesz == 4 &&
        std::memcmp(name_span.data(), "GNU\0", 4) == 0 && descsz > 0) {
      return toLowerHex(desc_span);
    }
  }
  return std::nullopt;
}

}  // namespace detail

// Parse an ELF64 little-endian binary's PT_NOTE segments for NT_GNU_BUILD_ID.
inline std::optional<std::string> parseElf64GnuBuildId(std::span<const uint8_t> elf) {
  if (elf.size() < 64) return std::nullopt;
  if (elf[0] != 0x7Fu || elf[1] != 'E' || elf[2] != 'L' || elf[3] != 'F') return std::nullopt;
  if (elf[4] != 2u || elf[5] != 1u) return std::nullopt;  // ELF64 little-endian

  const uint64_t phoff = detail::readU64Le(elf, 32);
  const uint16_t phentsize = detail::readU16Le(elf, 54);
  const uint16_t phnum = detail::readU16Le(elf, 56);
  if (phentsize < 56) return std::nullopt;

  constexpr uint32_t kPtNote = 4;
  for (uint16_t i = 0; i < phnum; ++i) {
    const uint64_t pos = phoff + static_cast<uint64_t>(i) * phentsize;
    if (pos + 56 > elf.size()) break;
    if (detail::readU32Le(elf, pos) != kPtNote) continue;
    const uint64_t p_offset = detail::readU64Le(elf, pos + 8);
    const uint64_t p_filesz = detail::readU64Le(elf, pos + 32);
    if (p_offset > elf.size() || p_filesz > elf.size() - p_offset) continue;
    if (auto id = detail::scanNoteSegment(elf.subspan(p_offset, p_filesz))) return id;
  }
  return std::nullopt;
}

inline std::optional<std::string> readElf64GnuBuildIdFromFile(const std::string& path) {
  std::ifstream file(path, std::ios::binary | std::ios::ate);
  if (!file) return std::nullopt;
  const auto sz = file.tellg();
  if (sz <= 0 || sz > 256 * 1024 * 1024) return std::nullopt;
  file.seekg(0, std::ios::beg);
  std::vector<uint8_t> bytes(static_cast<size_t>(sz));
  if (!file.read(reinterpret_cast<char*>(bytes.data()), sz)) return std::nullopt;
  return parseElf64GnuBuildId(bytes);
}

inline void verifyExecutableBuildId(std::string_view expected_build_id,
                                    const std::string& exe_path = "/proc/self/exe") {
  if (expected_build_id.empty()) return;
  const auto actual = readElf64GnuBuildIdFromFile(exe_path);
  if (!actual || *actual != expected_build_id) {
    throw std::runtime_error(
        "omarchy-canvas: rebuild required; running Hyprland ELF build ID (" +
        (actual ? *actual : std::string("unavailable")) + ") does not match compiled ID (" +
        std::string(expected_build_id) + "); run: omarchy-canvas rebuild");
  }
}

}  // namespace omarchy::canvas
