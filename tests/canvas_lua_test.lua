-- Tests lua/canvas.lua across Hyprland's two config passes with stubbed hl and o tables.
-- Usage: OMARCHY_CANVAS_PLUGIN=<existing file> lua tests/canvas_lua_test.lua lua/canvas.lua
local script = assert(arg[1], "usage: canvas_lua_test.lua path/to/canvas.lua")
local failures = 0

local function check(name, ok)
  print((ok and "ok   " or "FAIL ") .. name)
  if not ok then failures = failures + 1 end
end

local function run_pass(opts)
  local calls = { loads = {}, binds = {}, rebinds = {}, configs = {}, gestures = {}, dispatched = {}, maps = {} }
  local canvas_state = opts.state
  _G.hl = {
    plugin = {
      load = function(path) table.insert(calls.loads, path) end,
      omarchy_canvas = opts.loaded and {
        xreal_transition = function() return opts.transition or false end,
        state = function() return canvas_state end,
        map = function(cmd) table.insert(calls.maps, cmd) return true end,
      } or nil,
    },
    config = function(t) table.insert(calls.configs, t) end,
    gesture = function(t) table.insert(calls.gestures, t) end,
    dispatch = function(d) table.insert(calls.dispatched, d) end,
    dsp = {
      workspace = { toggle_special = function(name) return "toggle_special:" .. name end },
      global = function(name) return "global:" .. name end,
      focus = function(t) return "focus:" .. t.workspace end,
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
  package.loaded["hypr.canvas-glasses"] = nil
  package.preload["hypr.canvas-glasses"] = opts.glasses and function() return opts.glasses end or nil
  dofile(script)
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
local cfg = second.configs[1] and second.configs[1].plugin and second.configs[1].plugin.omarchy_canvas
check("pass 2 pushes theme titlebar colors", cfg ~= nil and cfg.titlebar_bg ~= nil and cfg.titlebar_fg ~= nil)
check("SUPER+E toggles the Map", second.binds["SUPER + E"] == "hyprctl canvas-map toggle")
check("SUPER+L uses the four-way cycle", second.rebinds["SUPER + L"] == "omarchy-canvas-layout-toggle")
check("SUPER+ALT+L cycles back", second.rebinds["SUPER + ALT + L"] == "omarchy-canvas-layout-toggle back")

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
check("pass 1 leaves gestures alone", #first.gestures == 0)
check("swipe up is unset before rebinding", unset(second, "up") ~= nil)
check("swipe down is unset before rebinding", unset(second, "down") ~= nil)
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
  check("swipe up in working mode opens the Map", second.maps[#second.maps] == "open")
  local maps_before = #second.maps
  second.set_state(nil); up()
  check("swipe up off canvas toggles the AI console", second.dispatched[#second.dispatched] == "toggle_special:qconsole")
  check("off canvas never touches the Map", #second.maps == maps_before)
end
check("swipe left is unset before rebinding", unset(second, "left") ~= nil)
check("swipe right is unset before rebinding", unset(second, "right") ~= nil)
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

-- Users who turned Omarchy's default bindings off keep their own.
local opted_out = run_pass({ loaded = true, default_bindings = false })
check("no binds when default bindings are off", next(opted_out.binds) == nil and next(opted_out.rebinds) == nil)

-- Package removed: the stub stays harmless.
local saved = os.getenv("OMARCHY_CANVAS_PLUGIN")
local missing = (function()
  local calls = { loads = 0 }
  _G.hl = { plugin = { load = function() calls.loads = calls.loads + 1 end } }
  local env_script = io.open(script):read("a"):gsub('os.getenv%("OMARCHY_CANVAS_PLUGIN"%)', '"/nonexistent/omarchy-canvas.so"')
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
    local o = c.plugin and c.plugin.omarchy_canvas
    if o and (o.glasses_enabled ~= nil or o.glasses_window_width ~= nil or o.glasses_max_stack ~= nil) then
      return o
    end
  end
end
check("no glasses file, no glasses options", glasses_config(run_pass({ loaded = true })) == nil)
local with_file = glasses_config(run_pass({ loaded = true, glasses = {
  enabled = true, window_width = 0.25, max_stack = 2.0, new_window = "column", scroll_fingers = 3,
  single_window_width = "wide", snap_to_center = false,
} }))
check("glasses file values reach the plugin", with_file ~= nil and with_file.glasses_window_width == 0.25
  and with_file.glasses_new_window == "column" and with_file.glasses_snap_to_center == false)
check("glasses integers are integers", with_file ~= nil and math.type(with_file.glasses_max_stack) == "integer")
check("a setting of the wrong type is left out", with_file ~= nil and with_file.glasses_single_window_width == nil)
check("pass 1 sets no glasses options", glasses_config(run_pass({ loaded = false, glasses = { enabled = false } })) == nil)

os.exit(failures == 0 and 0 or 1)
