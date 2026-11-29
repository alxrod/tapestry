-- omarchy-canvas: the infinite canvas as a fourth Omarchy workspace layout.
--
-- Installed to /usr/share/omarchy-canvas/canvas.lua. `omarchy-canvas enable` writes a one-line
-- stub into ~/.local/state/omarchy/toggles/hypr/, which Omarchy's default/hypr/toggles.lua
-- loads on every config pass, after Omarchy's defaults and the user's own bindings, and before
-- the saved workspace layouts.
--
-- Nothing here edits Omarchy. A workspace becomes a canvas through Omarchy's own saved layout
-- files (o.workspace_mode({ mode = "canvas" })), which turn into an ordinary Hyprland workspace
-- rule. The plugin registers a real tiled layout named "canvas"; until it has loaded, Hyprland
-- treats the unknown name as dwindle, so nothing breaks before load or after uninstall.

local PLUGIN = os.getenv("OMARCHY_CANVAS_PLUGIN") or "/usr/lib/omarchy-canvas/omarchy-canvas.so"
local TOGGLE = "omarchy-canvas-layout-toggle"

local function installed()
  local file = io.open(PLUGIN, "r")
  if not file then
    return false
  end
  file:close()
  return true
end

if not installed() then
  return
end

-- Hyprland loads requested plugins after the config pass and reloads the config when the set
-- changes, and unloads any plugin a pass stops asking for, so this runs on every pass.
hl.plugin.load(PLUGIN)

-- The first pass only queues the plugin. Its options and functions exist from the next pass.
if not (hl.plugin and hl.plugin.omarchy_canvas) then
  return
end

-- Map card titlebars follow the current Omarchy theme, the same way Omarchy's floating-mode
-- titlebars do: the theme's raised surface, falling back to its selection color.
local function theme_colors()
  local colors = {}
  local file = io.open((os.getenv("HOME") or "") .. "/.local/state/omarchy/current/theme/colors.toml", "r")

  if file then
    for line in file:lines() do
      local key, value = line:match('^%s*([%w_]+)%s*=%s*"#(%x%x%x%x%x%x)"')
      if key then
        colors[key] = "rgb(" .. value .. ")"
      end
    end
    file:close()
  end

  local background = colors.background or "rgb(1a1b26)"
  local titlebar = colors.lighter_background
  if not titlebar or titlebar == background then
    titlebar = colors.selection or background
  end

  return { titlebar = titlebar, foreground = colors.foreground or "rgb(c0caf5)" }
end

local colors = theme_colors()
hl.config({
  plugin = {
    omarchy_canvas = {
      titlebar_bg = colors.titlebar,
      titlebar_fg = colors.foreground,
    },
  },
})

-- Bindings. Users who turned Omarchy's default bindings off keep full control of theirs.
if _G.omarchy_default_bindings ~= false and o and o.bind then
  o.bind("SUPER + E", "Toggle canvas Map", "hyprctl canvas-map toggle")

  -- The stock cycle only knows dwindle, scrolling, and floating. The package's cycle adds
  -- canvas and otherwise writes the same saved layout files.
  if o.rebind then
    o.rebind("SUPER + L", "Cycle workspace layout", TOGGLE)
    o.rebind("SUPER + ALT + L", "Cycle workspace layout back", TOGGLE .. " back")
  end
end
