# Proposed upstream issue: function hooks on aarch64

A draft for hyprwm/Hyprland. Not filed yet.

---

**Title:** Plugin function hooks (`CFunctionHook::hook()`) always fail on aarch64

**Summary**

`HyprlandAPI::createFunctionHook()` succeeds on aarch64, but `CFunctionHook::hook()` on the
returned hook always returns false, so no plugin that hooks a Hyprland function can work there.
The trampoline code behind it is x86_64-only.

**Where**

`src/plugins/HookSystem.cpp`, at tag `v0.57.2` and on `main` (checked at `289e195da8`, 2026-12-01):

```cpp
bool CFunctionHook::hook() {

    // check for unsupported platforms
#if !defined(__x86_64__)
    return false;
#endif
```

`CFunctionHook::unhook()` has the same guard. The rest of `hook()` is x86_64-specific: it
measures instructions with udis86 in 64-bit x86 mode (`ud_set_mode(&udis, 64)`), patches the
function's start with a `jmp rel32` (`0xE9`), and relocates RIP-relative instructions into the
trampoline.

**Seen on**

Omarchy's aarch64 Hyprland 0.57.2 on Apple Silicon (Asahi). It was reported from a disassembly of
that build that `CFunctionHook::hook()` returns false straight away, which matches the source
above. The plugin that hit it (omarchy-canvas) failed to load on its first hook,
`Render::IHyprRenderer::renderWindow`. The source above was read from upstream through the GitHub
API; the disassembly of Omarchy's binary wasn't repeated for this draft.

**Effect on plugins**

A plugin that treats a failed hook as fatal doesn't load at all on aarch64, including the parts
that need no hook (layouts from `addTiledAlgo`, dispatchers, config values). Plugins can degrade
instead, but whatever they do by hooking is unavailable on every aarch64 machine: Asahi laptops,
ARM desktops, and ARM VMs.

**Request**

1. aarch64 support in `CFunctionHook`: an absolute branch (for example `ldr x16, #8; br x16;
   .quad target`, 16 bytes) at the function's start, and a trampoline that relocates the
   overwritten instructions, rewriting PC-relative ones (`adr`, `adrp`, `b`, `bl`, `b.cond`,
   `cbz`/`cbnz`, `tbz`/`tbnz`, literal `ldr`), followed by a branch back. The instruction cache
   needs flushing after the patch (`__builtin___clear_cache`).
2. Until then, a way for a plugin to know before hooking: either document that `hook()` is
   x86_64-only in `PluginAPI.hpp`, or expose something like `HyprlandAPI::functionHooksSupported()`,
   so plugins can say which features are off instead of failing in `PLUGIN_INIT`.
3. A log line from `hook()` on unsupported platforms, like the one it already writes when a
   function is hooked twice, so the failure is visible in Hyprland's log.
