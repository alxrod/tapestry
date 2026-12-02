// SPDX-License-Identifier: BSD-3-Clause
#include "load_log.hpp"

#include "build_identity.hpp"

#include <dlfcn.h>
#include <link.h>
#include <unistd.h>

#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <optional>
#include <span>
#include <string>
#include <system_error>

namespace omarchy::canvas {
namespace {

// Kept to a few hundred kB: past this the old lines move to loads.log.old.
constexpr std::uintmax_t kMaxBytes = 256 * 1024;

// ~/.local/state/omarchy-canvas (or under $XDG_STATE_HOME).
std::filesystem::path stateDir() {
  if (const char* state = std::getenv("XDG_STATE_HOME"); state && *state) {
    return std::filesystem::path(state) / "omarchy-canvas";
  }
  const char* home = std::getenv("HOME");
  return std::filesystem::path(home && *home ? home : "/tmp") / ".local/state/omarchy-canvas";
}

std::filesystem::path logPath() { return stateDir() / "loads.log"; }

struct Module {
  std::uintptr_t base = 0;
  std::uintptr_t end = 0;
  std::optional<std::string> build_id;
};

// This plugin's place in memory, and its build ID read from its own loaded note segment.
std::optional<Module> thisModule() {
  Dl_info info{};
  if (dladdr(reinterpret_cast<const void*>(&logPluginEvent), &info) == 0 || !info.dli_fbase) return std::nullopt;
  Module m;
  m.base = reinterpret_cast<std::uintptr_t>(info.dli_fbase);
  dl_iterate_phdr(
      [](dl_phdr_info* phdr, size_t, void* data) -> int {
        auto* mod = static_cast<Module*>(data);
        if (phdr->dlpi_addr != mod->base) return 0;
        for (int i = 0; i < phdr->dlpi_phnum; ++i) {
          const auto& p = phdr->dlpi_phdr[i];
          if (p.p_type == PT_LOAD) {
            mod->end = std::max<std::uintptr_t>(mod->end, phdr->dlpi_addr + p.p_vaddr + p.p_memsz);
          } else if (p.p_type == PT_NOTE && !mod->build_id) {
            const auto* bytes = reinterpret_cast<const std::uint8_t*>(phdr->dlpi_addr + p.p_vaddr);
            mod->build_id = detail::scanNoteSegment(std::span(bytes, p.p_memsz));
          }
        }
        return 1;
      },
      &m);
  return m;
}

}  // namespace

void logPluginEvent(const char* event) noexcept {
  try {
    const auto path = logPath();
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    if (std::filesystem::file_size(path, ec) > kMaxBytes && !ec) {
      std::filesystem::rename(path, std::filesystem::path(path).concat(".old"), ec);
    }
    const auto mod = thisModule();
    const auto now = std::chrono::zoned_time(std::chrono::current_zone(),
                                             std::chrono::floor<std::chrono::milliseconds>(std::chrono::system_clock::now()));
    std::ofstream out(path, std::ios::app);
    out << std::format("{:%F %T %Z} {} hyprland_pid={} base={:#x} end={:#x} build_id={}\n", now, event, getpid(),
                       mod ? mod->base : 0, mod ? mod->end : 0, mod && mod->build_id ? *mod->build_id : "unknown");
  } catch (...) {
    // Logging must never take the plugin down.
  }
}

void writeDisabledFeatures(const std::string& contents) noexcept {
  try {
    const auto path = stateDir() / "disabled-features";
    std::error_code ec;
    if (contents.empty()) {
      std::filesystem::remove(path, ec);
      return;
    }
    std::filesystem::create_directories(path.parent_path(), ec);
    // Whole or not at all: status never reads half a file.
    const auto tmp = std::filesystem::path(path).concat(".tmp");
    {
      std::ofstream out(tmp, std::ios::trunc);
      out << contents;
      if (!out) return;
    }
    std::filesystem::rename(tmp, path, ec);
  } catch (...) {
    // Like the log: never takes the plugin down.
  }
}

}  // namespace omarchy::canvas
