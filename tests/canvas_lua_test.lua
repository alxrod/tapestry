-- Tests lua/canvas.lua across Hyprland's two config passes with stubbed hl and o tables.
-- Usage: OMARCHY_CANVAS_PLUGIN=<existing file> lua tests/canvas_lua_test.lua lua/canvas.lua
local script = assert(arg[1], "usage: canvas_lua_test.lua path/to/canvas.lua")
local failures = 0

local function check(name, ok)
  print((ok and "ok   " or "FAIL ") .. name)
  if not ok then failures = failures + 1 end
end

local function run_pass(opts)
  local calls = { loads = {}, binds = {}, rebinds = {}, configs = {} }
  _G.hl = {
    plugin = {
      load = function(path) table.insert(calls.loads, path) end,
      omarchy_canvas = opts.loaded and {} or nil,
    },
    config = function(t) table.insert(calls.configs, t) end,
  }
  _G.o = {
    bind = function(keys, desc, cmd) calls.binds[keys] = cmd end,
    rebind = function(keys, desc, cmd) calls.rebinds[keys] = cmd end,
  }
  _G.omarchy_default_bindings = opts.default_bindings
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

os.exit(failures == 0 and 0 or 1)
