-- tapestry: an infinite canvas as a fourth Omarchy workspace layout.
--
-- Installed to /usr/share/omarchy-tapestry/tapestry.lua. `tapestry enable` writes a one-line
-- stub into ~/.local/state/omarchy/toggles/hypr/, which Omarchy's default/hypr/toggles.lua
-- loads on every config pass, after Omarchy's defaults and the user's own bindings, and before
-- the saved workspace layouts.
--
-- Nothing here edits Omarchy. A workspace becomes a tapestry through Omarchy's own saved layout
-- files (o.workspace_mode({ mode = "tapestry" })), which turn into an ordinary Hyprland workspace
-- rule. The plugin registers a real tiled layout named "tapestry"; until it has loaded, Hyprland
-- treats the unknown name as dwindle, so nothing breaks before load or after uninstall.

local PLUGIN = os.getenv("OMARCHY_CANVAS_PLUGIN") or "/usr/lib/omarchy-tapestry/omarchy-tapestry.so"
local TOGGLE = "tapestry-layout-toggle"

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

-- Chrome's accessibility tree for coding agents (`tapestry agent hypruse ui`, click_ui): Chrome builds
-- it only while the session's accessibility switch is on, which is off at every login, and reads
-- the switch once as it starts (Omarchy pre-warms it two seconds into the session). While
-- `tapestry enable` has set this up (its chrome-a11y file), the switch comes on as Hyprland starts.
-- Before the plugin check: the first pass, the one Hyprland starts with, returns there.
do
  local state = os.getenv("XDG_STATE_HOME")
  if not state or state == "" then state = (os.getenv("HOME") or "") .. "/.local/state" end
  local flag = io.open(state .. "/tapestry/chrome-a11y", "r")
  if flag then
    flag:close()
    if hl.on and hl.exec_cmd then
      hl.on("hyprland.start", function()
        hl.exec_cmd('h=$(command -v hypruse || echo "$HOME/.local/bin/hypruse"); "$h" a11y on >/dev/null 2>&1')
      end)
    end
  end
end

-- Hyprland loads requested plugins after the config pass and reloads the config when the set
-- changes, and unloads any plugin a pass stops asking for, so this runs on every pass.
hl.plugin.load(PLUGIN)

-- The first pass only queues the plugin. Its options and functions exist from the next pass.
if not (hl.plugin and hl.plugin.tapestry) then
  return
end

-- XREAL glasses in ultrawide are shown at the plugin's scale (125%). The plugin sets it when they
-- arrive; said again here, on every pass, a config reload (a theme change, say) keeps it instead
-- of showing the glasses at Hyprland's own scale for a moment.
if hl.plugin.tapestry.xreal_monitor_rules and hl.monitor then
  for _, rule in ipairs(hl.plugin.tapestry.xreal_monitor_rules()) do
    hl.monitor(rule)
  end
end

-- Map card titlebars follow the current Omarchy theme, the same way Omarchy's floating-mode
-- titlebars do: the theme's raised surface, falling back to its selection color.
local function theme_colors()
  local hex = {}
  local file = io.open((os.getenv("HOME") or "") .. "/.local/state/omarchy/current/theme/colors.toml", "r")

  if file then
    for line in file:lines() do
      local key, value = line:match('^%s*([%w_]+)%s*=%s*"#(%x%x%x%x%x%x)"')
      if key then
        hex[key] = value:lower()
      end
    end
    file:close()
  end

  local function rgb(value) return value and ("rgb(" .. value .. ")") or nil end
  -- a, shifted toward b by t (0..1), per channel.
  local function mix(a, b, t)
    local out = ""
    for i = 1, 5, 2 do
      local x, y = tonumber(a:sub(i, i + 1), 16), tonumber(b:sub(i, i + 1), 16)
      out = out .. string.format("%02x", math.floor(x + (y - x) * t + 0.5))
    end
    return out
  end

  local background = hex.background or "1a1b26"
  local foreground = hex.foreground or "c0caf5"
  local titlebar = hex.lighter_background
  if not titlebar or titlebar == background then
    titlebar = hex.selection or background
  end

  -- The Map's ground is the theme's own background, its dots 12% toward the foreground, unless the
  -- theme sets them with canvas_* keys. On the glasses the plugin draws its own black ground.
  local ground = hex.canvas_map_bg or background
  return {
    map_bg = rgb(ground),
    map_dot = rgb(hex.canvas_map_dot or mix(ground, foreground, 0.12)),
    titlebar = rgb(hex.canvas_titlebar_bg or titlebar),
    foreground = rgb(hex.canvas_titlebar_fg or foreground),
  }
end

local colors = theme_colors()
hl.config({
  plugin = {
    tapestry = {
      map_bg = colors.map_bg,
      map_dot = colors.map_dot,
      titlebar_bg = colors.titlebar,
      titlebar_fg = colors.foreground,
    },
  },
})

-- Focus mode on XREAL glasses tiles as a scrolling row; its settings are in
-- ~/.config/hypr/tapestry-glasses.lua (defaults: /usr/share/omarchy-tapestry/tapestry-glasses.lua). It is
-- loaded with require, so Hyprland reloads the config when the file is saved. Without the file,
-- or for a setting it leaves out, the plugin's defaults apply.
local GLASSES_SETTINGS = {
  enabled = "boolean",
  width = "number",
  full_width = "number",
  laptop_width = "number",
  laptop_full_width = "number",
  min_width = "number",
  laptop_min_width = "number",
  max_stack = "integer",
  new_window = "string",
  scroll_fingers = "integer",
  scroll_speed = "number",
  snap_to_center = "boolean",
  follow_focus = "boolean",
  laptop = "boolean",
  island = "boolean",
  dark_ground = "boolean",
}

local function glasses_settings()
  local ok, settings = pcall(require, "hypr.tapestry-glasses")
  if not ok then
    -- A missing file is fine; a broken one is worth saying so.
    if not tostring(settings):find("module 'hypr.tapestry-glasses' not found", 1, true) then
      print("tapestry: ~/.config/hypr/tapestry-glasses.lua: " .. tostring(settings))
    end
    return nil
  end
  if type(settings) ~= "table" then
    return nil
  end

  local values = {}
  for key, kind in pairs(GLASSES_SETTINGS) do
    local value = settings[key]
    if kind == "integer" and type(value) == "number" then
      values["glasses_" .. key] = math.floor(value)
    elseif type(value) == kind then
      values["glasses_" .. key] = value
    end
  end
  return next(values) and values or nil
end

local glasses = glasses_settings()
if glasses then
  hl.config({ plugin = { tapestry = glasses } })
end

-- An XDG base directory: the variable, or its default under HOME.
local function xdg_dir(variable, default)
  local dir = os.getenv(variable)
  if not dir or dir == "" then
    dir = (os.getenv("HOME") or "") .. "/" .. default
  end
  return dir
end

local function exists(path)
  local file = io.open(path, "r")
  if not file then
    return false
  end
  file:close()
  return true
end

-- XREAL wear detection: the flag decides, both ways. Set it with `tapestry wear on|off` (Trigger >
-- Toggle in the Omarchy menu), not by hand; an older plugin binary registered it on by default, and
-- this keeps that from leaving it on while `tapestry wear` says off.
-- The laptop's look on the glasses works the same way: `tapestry glasses-theme laptop` (Tapestry >
-- Laptop Theme on Glasses) writes the flag, and the plugin then draws the wallpaper ground and the
-- whole bar on the glasses, as on the laptop, in place of the black ground and the island.
local state_dir = xdg_dir("XDG_STATE_HOME", ".local/state") .. "/tapestry"
hl.config({ plugin = { tapestry = {
  xreal_wear_switch = exists(state_dir .. "/wear-switch-on"),
  glasses_laptop_theme = exists(state_dir .. "/glasses-theme-laptop"),
} } })

-- passkey-push on the glasses. cable-uhid-bridge shows a QR code window (app id cable-uhid-bridge)
-- for a passkey sign-in, and passkey-push sends the same link to the phone. On the glasses the QR
-- code is no use, so while they show (`tapestry bar glasses` wrote "glasses" to the screen file)
-- and passkey-push is set up (`passkey-push pair` wrote its env file), the window opens on a
-- hidden special workspace, without focus, and passkey-push shows a notification instead. It is
-- only hidden: closing it would cancel the sign-in. render_unfocused keeps it drawing there, so it
-- still acts on the close that passkey-push's "Cancel sign-in" sends. `tapestry bar` calls
-- tapestry_screen_changed() as the screen changes, and passkey-push when it starts.
local PASSKEY_RULE = "tapestry-passkey-push"

function tapestry_screen_changed()
  local screen = ""
  local file = io.open(xdg_dir("XDG_STATE_HOME", ".local/state") .. "/tapestry/screen", "r")
  if file then
    screen = file:read("*l") or ""
    file:close()
  end
  hl.window_rule({
    name = PASSKEY_RULE,
    enabled = screen == "glasses" and exists(xdg_dir("XDG_CONFIG_HOME", ".config") .. "/passkey-push/env"),
    match = { class = "^cable-uhid-bridge$" },
    workspace = "special:passkey-push silent",
    no_initial_focus = true,
    render_unfocused = true,
  })
end

tapestry_screen_changed()

-- Bindings. Users who turned Omarchy's default bindings off keep full control of theirs.
if _G.omarchy_default_bindings ~= false and o and o.bind then
  -- Only opens: in the Map the plugin takes SUPER+E (up out of a window group, nothing at the
  -- top), and an `open` that reaches here anyway (a dialog above the Map had the keys) changes
  -- nothing, so SUPER+E never closes the Map.
  o.bind("SUPER + E", "Open the Map (in it: up out of a window group)", "hyprctl tapestry-map open")

  -- The stock cycle only knows dwindle, scrolling, and floating. The package's cycle adds
  -- tapestry and otherwise writes the same saved layout files.
  if o.rebind then
    o.rebind("SUPER + L", "Cycle workspace layout", TOGGLE)
    o.rebind("SUPER + ALT + L", "Cycle workspace layout back", TOGGLE .. " back")

    -- In a tapestry's row, SUPER+F toggles the focused window between full width (the
    -- laptop's whole view, half the glasses') and the width it had. Anywhere else, the Map
    -- included, it stays Omarchy's full screen.
    o.rebind("SUPER + F", "Full screen (full width in a tapestry row)", function()
      local canvas = hl.plugin and hl.plugin.tapestry
      if canvas and canvas.full_width and canvas.full_width() then
        return
      end
      hl.dispatch(hl.dsp.window.fullscreen({ mode = "fullscreen" }))
    end)
  end
end

-- Touchpad: on a tapestry, three fingers up opens the Map, and down and side swipes do
-- nothing, so a pan never pops the Omarchy menu or jumps workspace. Inside the Map, three fingers
-- pan it, and a swipe straight down leaves it; the plugin takes those swipes before any gesture
-- here sees them. Anywhere else they keep Omarchy's meaning (up: the AI console, down: the
-- Omarchy menu, sideways: switch workspace).
-- Hyprland allows one gesture per finger count and direction, so Omarchy's are unset first.
-- Users who turned Omarchy's default gestures off keep their own.
if _G.omarchy_default_gestures ~= false and hl.gesture then
  -- Omarchy 4.5 (stable) has no default gestures, and unsetting one that isn't there is a
  -- config error: unset only what Omarchy's gestures.lua (4.6 on) set. Drop the file check
  -- when stable reaches Omarchy 4.6.
  local gestures_file = io.open((os.getenv("OMARCHY_PATH") or "/usr/share/omarchy") .. "/default/hypr/gestures.lua")
  if gestures_file then gestures_file:close() end
  local omarchy_sets_gestures = gestures_file ~= nil
  local function unset(direction)
    if omarchy_sets_gestures then hl.gesture({ fingers = 3, direction = direction, action = "unset" }) end
  end
  local function canvas_state()
    local canvas = hl.plugin and hl.plugin.tapestry
    return canvas and canvas.state and canvas.state() or nil
  end

  unset("up")
  hl.gesture({
    fingers = 3,
    direction = "up",
    action = function()
      local state = canvas_state()
      if state == "working" then
        hl.plugin.tapestry.map("open")
      elseif state == nil then
        hl.dispatch(hl.dsp.workspace.toggle_special("qconsole"))
      end
    end,
  })

  unset("down")
  hl.gesture({
    fingers = 3,
    direction = "down",
    action = function()
      if canvas_state() == nil then
        hl.dispatch(hl.dsp.global("omarchy:menu.root"))
      end
    end,
  })

  -- Side swipes switch workspaces in Omarchy. On a tapestry they do nothing, so a
  -- sideways trackpad motion can't jump away from the tapestry mid-pan.
  for _, side in ipairs({ { direction = "left", workspace = "r-1" }, { direction = "right", workspace = "r+1" } }) do
    unset(side.direction)
    hl.gesture({
      fingers = 3,
      direction = side.direction,
      action = function()
        if canvas_state() == nil then
          hl.dispatch(hl.dsp.focus({ workspace = side.workspace }))
        end
      end,
    })
  end
end

-- XREAL glasses stand in for the laptop panel and share its workspaces (the plugin puts them on
-- the panel's block in Omarchy's monitor state). While they blink out to change mode, or have
-- just been unplugged and the panel isn't back yet, only Hyprland's FALLBACK output is left, and
-- Omarchy would renumber every workspace into a block of its own: 2 would come back as 21.
-- Hyprland returns the workspaces, numbers intact, to the screen that comes next, so Omarchy's
-- reconcile is skipped until a real screen is there.
if o and o.workspaces and o.workspaces.reconcile and not o.workspaces.canvas_reconcile then
  local reconcile = o.workspaces.reconcile
  o.workspaces.canvas_reconcile = reconcile
  o.workspaces.reconcile = function(added, gone)
    local canvas = hl.plugin and hl.plugin.tapestry
    if canvas and canvas.xreal_transition and canvas.xreal_transition() and hl.get_monitors then
      local real = false
      for _, monitor in ipairs(hl.get_monitors()) do
        if monitor.name ~= "FALLBACK" and monitor.name ~= gone and not monitor.is_mirror then
          real = true
        end
      end
      if not real then
        return
      end
    end
    return reconcile(added, gone)
  end
end
