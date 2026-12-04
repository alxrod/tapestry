// SPDX-License-Identifier: MIT
#pragma once
// Hyprland 0.56: one CWorkspace class, no Workspace namespace.
#include <hyprland/src/desktop/Workspace.hpp>
namespace Workspace {
  using CHLWorkspace = ::CWorkspace;
  enum class eWorkspaceType : uint8_t { NORMAL, SPECIAL };
  struct SWorkspaceNumberedID { WORKSPACEID id; };
}
