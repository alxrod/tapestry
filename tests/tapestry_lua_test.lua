-- Tests lua/tapestry.lua across Hyprland's two config passes with stubbed hl and o tables.
-- Usage: OMARCHY_CANVAS_PLUGIN=<existing file> lua tests/tapestry_lua_test.lua lua/tapestry.lua
local script = assert(arg[1], "usage: tapestry_lua_test.lua path/to/tapestry.lua")
local failures = 0

local function check(name, ok)
  print((ok and "ok   " or "FAIL ") .. name)
  if not ok then failures = failures + 1 end
end

-- Omarchy trees for $OMARCHY_PATH: 4.6 on ships default gestures (default/hypr/gestures.lua);
-- 4.5 (stable) has none. Passes run against the 4.6 tree unless they name another.
local function omarchy_tree(with_gestures)
  local dir = os.tmpname()
  os.remove(dir)
  assert(os.execute("mkdir -p '" .. dir .. "/default/hypr'"))
  if with_gestures then assert(io.open(dir .. "/default/hypr/gestures.lua", "w")):close() end
  return dir
end
local omarchy_with_gestures, omarchy_without_gestures = omarchy_tree(true), omarchy_tree(false)
local function remove_omarchy_trees()
  os.execute("rm -rf '" .. omarchy_with_gestures .. "' '" .. omarchy_without_gestures .. "'")
end

local function run_pass(opts)
  local calls = { loads = {}, binds = {}, rebinds = {}, configs = {}, gestures = {}, dispatched = {}, maps = {},
                  monitors = {}, window_rules = {}, events = {}, execs = {} }
  local canvas_state = opts.state
  _G.hl = {
    plugin = {
      load = function(path) table.insert(calls.loads, path) end,
      tapestry = opts.loaded and {
        xreal_transition = function() return opts.transition or false end,
        state = function() return canvas_state end,
        map = function(cmd) table.insert(calls.maps, cmd) return true end,
        full_width = function() return opts.full_width_handled or false end,
        xreal_monitor_rules = function() return opts.monitor_rules or {} end,
      } or nil,
    },
    monitor = function(t) table.insert(calls.monitors, t) end,
    window_rule = function(t) table.insert(calls.window_rules, t) end,
    config = function(t) table.insert(calls.configs, t) end,
    gesture = function(t) table.insert(calls.gestures, t) end,
    dispatch = function(d) table.insert(calls.dispatched, d) end,
    on = function(event, fn) table.insert(calls.events, { event = event, fn = fn }) end,
    exec_cmd = function(cmd) table.insert(calls.execs, cmd) end,
    dsp = {
      workspace = { toggle_special = function(name) return "toggle_special:" .. name end },
      global = function(name) return "global:" .. name end,
      focus = function(t) return "focus:" .. t.workspace end,
      window = { fullscreen = function(t) return "fullscreen:" .. t.mode end },
    },
  }
  calls.set_state = function(st) canvas_state = st end
  calls.reconciles = {}
  _G.hl.get_monitors = function() return opts.monitors or { { name = "DP-3" } } end
  _G.o = {
    bind = function(keys, desc, cmd) calls.binds[keys] = cmd end,
    rebind = function(keys, desc, cmd) calls.rebinds[keys] = cmd end,
    workspaces = { reconcile = function(added, gone) table.insert(calls.reconciles, { added, gone }) end },
  }
  _G.omarchy_default_bindings = opts.default_bindings
  _G.omarchy_default_gestures = opts.default_gestures
  package.loaded["hypr.tapestry-glasses"] = nil
  package.preload["hypr.tapestry-glasses"] = opts.glasses and function() return opts.glasses end or nil
  local getenv = os.getenv
  os.getenv = function(name)
    if name == "OMARCHY_PATH" then return opts.omarchy_path or omarchy_with_gestures end
    return getenv(name)
  end
  local ok, err = pcall(dofile, script)
  os.getenv = getenv
  if not ok then
    remove_omarchy_trees()
    error(err, 0)
  end
  return calls
end

-- Pass 1: the plugin is only queued; nothing else may touch plugin options yet.
local first = run_pass({ loaded = false })
check("pass 1 requests the plugin", #first.loads == 1)
check("pass 1 sets no plugin options", #first.configs == 0)
check("pass 1 binds nothing", next(first.binds) == nil and next(first.rebinds) == nil)

-- Pass 2: the plugin is loaded; it is requested again so Hyprland keeps it loaded.
local second = run_pass({ loaded = true })
check("pass 2 still requests the plugin", #second.loads == 1)
local cfg = second.configs[1] and second.configs[1].plugin and second.configs[1].plugin.tapestry
check("pass 2 pushes theme titlebar colors", cfg ~= nil and cfg.titlebar_bg ~= nil and cfg.titlebar_fg ~= nil)
check("pass 2 pushes the Map ground", cfg ~= nil and cfg.map_bg ~= nil and cfg.map_dot ~= nil)
check("no glasses, no monitor rules", #second.monitors == 0)

check("SUPER+E opens the Map", second.binds["SUPER + E"] == "hyprctl tapestry-map open")
check("SUPER+L uses the four-way cycle", second.rebinds["SUPER + L"] == "tapestry-layout-toggle")
check("SUPER+ALT+L cycles back", second.rebinds["SUPER + ALT + L"] == "tapestry-layout-toggle back")
local super_f = second.rebinds["SUPER + F"]
check("SUPER+F is rebound", type(super_f) == "function")
if type(super_f) == "function" then
  local before = #second.dispatched
  super_f()
  check("SUPER+F outside a canvas row is Omarchy's full screen", second.dispatched[#second.dispatched] == "fullscreen:fullscreen" and #second.dispatched == before + 1)
end

-- Three-finger swipes: Omarchy's up/down are unset, then rebound to work canvas-aware.
local function gesture(calls, dir)
  local found
  for _, g in ipairs(calls.gestures) do
    if g.fingers == 3 and g.direction == dir and type(g.action) == "function" then found = g.action end
  end
  return found
end
local function unset(calls, dir)
  for i, g in ipairs(calls.gestures) do
    if g.fingers == 3 and g.direction == dir and g.action == "unset" then return i end
  end
end
local function unset_before_rebind(calls, dir)
  local unset_at = unset(calls, dir)
  for i, g in ipairs(calls.gestures) do
    if g.fingers == 3 and g.direction == dir and type(g.action) == "function" then
      return unset_at ~= nil and unset_at < i
    end
  end
  return false
end
check("pass 1 leaves gestures alone", #first.gestures == 0)
check("swipe up is unset before rebinding", unset_before_rebind(second, "up"))
check("swipe down is unset before rebinding", unset_before_rebind(second, "down"))
local down = gesture(second, "down")
check("swipe down is rebound", down ~= nil)
if down then
  local before = #second.dispatched
  second.set_state("working"); down()
  second.set_state("map"); down()
  check("swipe down never opens the Omarchy menu on a canvas workspace", #second.dispatched == before)
  second.set_state(nil); down()
  check("swipe down off canvas opens the Omarchy menu", second.dispatched[#second.dispatched] == "global:omarchy:menu.root")
end
local up = gesture(second, "up")
check("swipe up is rebound", up ~= nil)
if up then
  second.set_state("working"); up()
  check("swipe up in focus mode opens the Map", second.maps[#second.maps] == "open")
  local maps_before = #second.maps
  second.set_state(nil); up()
  check("swipe up off canvas toggles the AI console", second.dispatched[#second.dispatched] == "toggle_special:qconsole")
  check("off canvas never touches the Map", #second.maps == maps_before)
end
check("swipe left is unset before rebinding", unset_before_rebind(second, "left"))
check("swipe right is unset before rebinding", unset_before_rebind(second, "right"))
local left, right = gesture(second, "left"), gesture(second, "right")
check("side swipes are rebound", left ~= nil and right ~= nil)
if left and right then
  local before = #second.dispatched
  second.set_state("working"); left(); right()
  second.set_state("map"); left(); right()
  check("side swipes do nothing on a canvas workspace", #second.dispatched == before)
  second.set_state(nil); left()
  check("swipe left off canvas goes to the previous workspace", second.dispatched[#second.dispatched] == "focus:r-1")
  right()
  check("swipe right off canvas goes to the next workspace", second.dispatched[#second.dispatched] == "focus:r+1")
end
local no_gestures = run_pass({ loaded = true, default_gestures = false })
check("no gestures when default gestures are off", #no_gestures.gestures == 0)
-- Omarchy 4.5 (stable) has no default gestures to unset (unsetting a missing one is a config error).
local stable = run_pass({ loaded = true, omarchy_path = omarchy_without_gestures })
check("nothing is unset without Omarchy's default gestures",
  not (unset(stable, "up") or unset(stable, "down") or unset(stable, "left") or unset(stable, "right")))
check("every swipe is still rebound without Omarchy's default gestures",
  gesture(stable, "up") and gesture(stable, "down") and gesture(stable, "left") and gesture(stable, "right") and true or false)

-- Users who turned Omarchy's default bindings off keep their own.
local opted_out = run_pass({ loaded = true, default_bindings = false })
check("no binds when default bindings are off", next(opted_out.binds) == nil and next(opted_out.rebinds) == nil)

-- Package removed: the stub stays harmless.
local saved = os.getenv("OMARCHY_CANVAS_PLUGIN")
local missing = (function()
  local calls = { loads = 0 }
  _G.hl = { plugin = { load = function() calls.loads = calls.loads + 1 end } }
  local env_script = io.open(script):read("a"):gsub('os.getenv%("OMARCHY_CANVAS_PLUGIN"%)', '"/nonexistent/omarchy-tapestry.so"')
  assert(load(env_script))()
  return calls
end)()
check("missing plugin file loads nothing", missing.loads == 0)
assert(saved, "set OMARCHY_CANVAS_PLUGIN to an existing file")

-- XREAL glasses blinking out: Omarchy's workspace reconcile waits for a real screen.
local function reconciled(opts)
  local calls = run_pass(opts)
  _G.o.workspaces.reconcile(nil, "DP-3")
  return #calls.reconciles
end
check("reconcile runs normally", reconciled({ loaded = true }) == 1)
check("reconcile waits while only FALLBACK is left in a glasses transition",
  reconciled({ loaded = true, transition = true, monitors = { { name = "FALLBACK" }, { name = "DP-3" } } }) == 0)
check("reconcile runs in a transition once a real screen is there",
  reconciled({ loaded = true, transition = true, monitors = { { name = "FALLBACK" }, { name = "eDP-1" } } }) == 1)
check("reconcile runs with only FALLBACK outside a transition",
  reconciled({ loaded = true, monitors = { { name = "FALLBACK" } } }) == 1)

-- Glasses settings: passed to the plugin as glasses_* options, only those of the right type.
local function glasses_config(calls)
  for _, c in ipairs(calls.configs) do
    local o = c.plugin and c.plugin.tapestry
    if o and (o.glasses_enabled ~= nil or o.glasses_width ~= nil or o.glasses_max_stack ~= nil) then
      return o
    end
  end
end
check("no glasses file, no glasses options", glasses_config(run_pass({ loaded = true })) == nil)
local with_file = glasses_config(run_pass({ loaded = true, glasses = {
  enabled = true, width = 0.25, laptop_full_width = 0.9, min_width = 0.25, max_stack = 2.0, new_window = "column",
  scroll_fingers = 3, full_width = "wide", snap_to_center = false,
  -- The widths before full widths: no longer settings, so left out.
  single_window_width = 0.40, window_width = 0.30,
} }))
check("glasses file values reach the plugin", with_file ~= nil and with_file.glasses_width == 0.25
  and with_file.glasses_laptop_full_width == 0.9 and with_file.glasses_min_width == 0.25
  and with_file.glasses_new_window == "column" and with_file.glasses_snap_to_center == false)
check("glasses integers are integers", with_file ~= nil and math.type(with_file.glasses_max_stack) == "integer")
check("a setting of the wrong type is left out", with_file ~= nil and with_file.glasses_full_width == nil)
check("old width settings are left out", with_file ~= nil and with_file.glasses_window_width == nil
  and with_file.glasses_single_window_width == nil)
check("pass 1 sets no glasses options", glasses_config(run_pass({ loaded = false, glasses = { enabled = false } })) == nil)

-- A theme with canvas_* keys (Canvas Lupine) sets the Map; one without gets the dark ground.
do
  local home = os.tmpname()
  os.remove(home)
  local dir = home .. "/.local/state/omarchy/current/theme"
  assert(os.execute("mkdir -p '" .. dir .. "'"))
  local getenv = os.getenv
  os.getenv = function(name) if name == "HOME" then return home end return getenv(name) end
  local function themed(colors)
    local f = assert(io.open(dir .. "/colors.toml", "w"))
    f:write(colors)
    f:close()
    local c = run_pass({ loaded = true })
    return c.configs[1].plugin.tapestry
  end
  local lupine = themed('background = "#fafafa"\nforeground = "#212121"\nlighter_background = "#f5f5f5"\n'
    .. 'canvas_map_bg = "#ececec"\ncanvas_map_dot = "#c6c6c6"\ncanvas_titlebar_bg = "#ffffff"\n')
  check("canvas_* keys set the Map ground", lupine.map_bg == "rgb(ececec)" and lupine.map_dot == "rgb(c6c6c6)")
  check("canvas_titlebar_bg wins over the theme surface", lupine.titlebar_bg == "rgb(ffffff)")
  check("titlebar text falls back to the foreground", lupine.titlebar_fg == "rgb(212121)")
  local plain = themed('background = "#1a1b26"\nforeground = "#c0caf5"\nlighter_background = "#24283b"\n')
  check("a theme without them gets its own background, dots 12% toward its foreground",
    plain.map_bg == "rgb(1a1b26)" and plain.map_dot == "rgb(2e303f)")
  check("a theme without them keeps its titlebar", plain.titlebar_bg == "rgb(24283b)")
  local light = themed('background = "#fafafa"\nforeground = "#212121"\n')
  check("a light theme gets a light Map with darker dots", light.map_bg == "rgb(fafafa)" and light.map_dot == "rgb(e0e0e0)")
  os.getenv = getenv
  os.execute("rm -rf '" .. home .. "'")
end

-- Wear detection: on only while `tapestry wear on`'s flag is there.
do
  local state = os.tmpname()
  os.remove(state)
  assert(os.execute("mkdir -p '" .. state .. "/tapestry'"))
  local getenv = os.getenv
  os.getenv = function(name) if name == "XDG_STATE_HOME" then return state end return getenv(name) end
  local function wear_switch(calls)
    for _, c in ipairs(calls.configs) do
      local o = c.plugin and c.plugin.tapestry
      if o and o.xreal_wear_switch ~= nil then return o.xreal_wear_switch end
    end
  end
  check("wear detection is off without the flag", wear_switch(run_pass({ loaded = true })) == false)
  assert(io.open(state .. "/tapestry/wear-switch-off", "w")):close()
  check("the old off flag means nothing now", wear_switch(run_pass({ loaded = true })) == false)
  assert(io.open(state .. "/tapestry/wear-switch-on", "w")):close()
  check("the flag turns wear detection on", wear_switch(run_pass({ loaded = true })) == true)
  check("pass 1 leaves wear detection alone", wear_switch(run_pass({ loaded = false })) == nil)
  os.getenv = getenv
  os.execute("rm -rf '" .. state .. "'")
end

-- The laptop's look on the glasses: on only while `tapestry glasses-theme laptop`'s flag is there.
do
  local state = os.tmpname()
  os.remove(state)
  assert(os.execute("mkdir -p '" .. state .. "/tapestry'"))
  local getenv = os.getenv
  os.getenv = function(name) if name == "XDG_STATE_HOME" then return state end return getenv(name) end
  local function laptop_theme(calls)
    for _, c in ipairs(calls.configs) do
      local o = c.plugin and c.plugin.tapestry
      if o and o.glasses_laptop_theme ~= nil then return o.glasses_laptop_theme end
    end
  end
  check("the glasses keep their own look without the flag", laptop_theme(run_pass({ loaded = true })) == false)
  assert(io.open(state .. "/tapestry/glasses-theme-dark", "w")):close()
  check("the dark glasses theme isn't the laptop's look", laptop_theme(run_pass({ loaded = true })) == false)
  assert(io.open(state .. "/tapestry/glasses-theme-laptop", "w")):close()
  check("the flag gives the glasses the laptop's look", laptop_theme(run_pass({ loaded = true })) == true)
  check("tapestry-glasses.lua can't set it: the flag decides",
    laptop_theme(run_pass({ loaded = true, glasses = { laptop_theme = false } })) == true)
  check("pass 1 leaves the glasses' look alone", laptop_theme(run_pass({ loaded = false })) == nil)
  os.getenv = getenv
  os.execute("rm -rf '" .. state .. "'")
end

-- Chrome's accessibility tree for agents: the session switch comes on as Hyprland starts, only
-- while `tapestry enable` has set it up (its chrome-a11y file), and from the first pass on.
do
  local state = os.tmpname()
  os.remove(state)
  assert(os.execute("mkdir -p '" .. state .. "/tapestry'"))
  local getenv = os.getenv
  os.getenv = function(name) if name == "XDG_STATE_HOME" then return state end return getenv(name) end
  local function start_hooks(calls)
    local n = 0
    for _, e in ipairs(calls.events) do if e.event == "hyprland.start" then n = n + 1 end end
    return n
  end
  check("no a11y start hook unless enable set it up", start_hooks(run_pass({ loaded = true })) == 0)
  assert(io.open(state .. "/tapestry/chrome-a11y", "w")):close()
  local first_pass = run_pass({ loaded = false })
  check("set up: the first pass hooks Hyprland's start", start_hooks(first_pass) == 1)
  for _, e in ipairs(first_pass.events) do if e.event == "hyprland.start" then e.fn() end end
  check("  which turns the session switch on with hypruse",
    first_pass.execs[1] ~= nil and first_pass.execs[1]:find("a11y on", 1, true) ~= nil)
  os.getenv = getenv
  os.execute("rm -rf '" .. state .. "'")
end

-- passkey-push's QR window: hidden only while the glasses show and passkey-push is set up.
do
  local root = os.tmpname()
  os.remove(root)
  local state, config = root .. "/state", root .. "/config"
  assert(os.execute("mkdir -p '" .. state .. "/tapestry' '" .. config .. "/passkey-push'"))
  local getenv = os.getenv
  os.getenv = function(name)
    if name == "XDG_STATE_HOME" then return state end
    if name == "XDG_CONFIG_HOME" then return config end
    return getenv(name)
  end
  local function write(path, text)
    local f = assert(io.open(path, "w"))
    f:write(text)
    f:close()
  end
  local function last_rule(calls)
    local rule = calls.window_rules[#calls.window_rules]
    return rule and rule.name == "tapestry-passkey-push" and rule or nil
  end
  local function hidden(calls)
    local rule = last_rule(calls)
    return rule ~= nil and rule.enabled == true
  end

  write(config .. "/passkey-push/env", "NTFY_TOPIC=pk-x\n")
  check("pass 1 sets no window rule", #run_pass({ loaded = false }).window_rules == 0)
  local calls = run_pass({ loaded = true })
  check("no screen file: the QR window shows", last_rule(calls) ~= nil and not hidden(calls))
  write(state .. "/tapestry/screen", "laptop\n")
  check("laptop: the QR window shows", not hidden(run_pass({ loaded = true })))
  write(state .. "/tapestry/screen", "glasses\n")
  calls = run_pass({ loaded = true })
  local rule = last_rule(calls)
  check("glasses: the QR window is hidden", hidden(calls))
  check("glasses: matched by the bridge's app id", rule ~= nil and rule.match.class == "^cable-uhid-bridge$")
  check("glasses: on a hidden special workspace, without focus, still drawing", rule ~= nil
    and rule.workspace == "special:passkey-push silent" and rule.no_initial_focus == true and rule.render_unfocused == true)

  -- tapestry bar runs tapestry_screen_changed() through hyprctl eval as the screen changes.
  check("tapestry_screen_changed is there for hyprctl eval", type(_G.tapestry_screen_changed) == "function")
  write(state .. "/tapestry/screen", "laptop\n")
  _G.tapestry_screen_changed()
  check("tapestry_screen_changed: laptop shows it again", not hidden(calls))
  write(state .. "/tapestry/screen", "glasses\n")
  _G.tapestry_screen_changed()
  check("tapestry_screen_changed: glasses hide it again", hidden(calls))

  os.remove(config .. "/passkey-push/env")
  check("glasses without passkey-push set up: the QR window shows", not hidden(run_pass({ loaded = true })))
  os.getenv = getenv
  os.execute("rm -rf '" .. root .. "'")
end

-- Glasses in ultrawide: their scale is a monitor rule on every pass, so a reload keeps it.
local glasses_rule = { output = "DP-3", mode = "preferred", position = "auto", scale = 1.25 }
local with_glasses = run_pass({ loaded = true, monitor_rules = { glasses_rule } })
check("the glasses' scale is a monitor rule", #with_glasses.monitors == 1
  and with_glasses.monitors[1].output == "DP-3" and with_glasses.monitors[1].scale == 1.25)
check("pass 1 sets no monitor rules", #run_pass({ loaded = false, monitor_rules = { glasses_rule } }).monitors == 0)

-- Last: a pass replaces the stubbed hl that earlier passes' gestures read.
local row = run_pass({ loaded = true, full_width_handled = true })
local row_f = row.rebinds["SUPER + F"]
if type(row_f) == "function" then row_f() end
check("SUPER+F in a canvas row only toggles full width", type(row_f) == "function" and #row.dispatched == 0)

remove_omarchy_trees()
os.exit(failures == 0 and 0 or 1)
