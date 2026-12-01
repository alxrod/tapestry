-- omarchy-canvas: how things look while XREAL glasses are plugged in.
--
-- Working mode tiles the windows you picked in the Map as the row described here, on the glasses
-- and on the laptop alike (`laptop`). Normal workspaces (dwindle, scrolling, floating) and the
-- Map itself are never changed by this file. The bar's widgets gather beside the clock (the last
-- setting).
--
-- `omarchy-canvas enable` copies this file to ~/.config/hypr/canvas-glasses.lua when you don't
-- have one yet. Edit that copy; Hyprland reloads it when you save. A setting you leave out, or
-- delete the copy, and the defaults below apply.
--
-- Moving windows in the row: SUPER+SHIFT+arrows swaps with the neighbor, as in Omarchy. Hyprland's
-- move in a direction, hl.dsp.window.move({ direction = "l" }) (not bound by Omarchy), takes a
-- window out of a shared column into one of its own, or into the neighbor's when it has room.
-- hl.dsp.layout("center") centers the focused window, "reset-width" undoes a resize by hand.
--
-- Widths are fractions of the glasses' usable width, inside Omarchy's outer gaps: 1.0 is the
-- whole view. The laptop uses the same pixel widths, so plugging the glasses in or out leaves every
-- window as wide as it was (as tall as the screen allows); a column wider than the laptop's view is
-- held to it. Windows sit side by side in columns. Leaving the Map, the row opens where the
-- windows you picked sat across it: pick a card on the right of the Map and its window opens on
-- the right of the glasses. A window alone gets `single_window_width`. From two on, every column gets `window_width`, so each
-- new window widens the row by that much, past the edges of the view if need be.
--
-- With the defaults:
--   1 window   40%
--   2 windows  30% each, the row 60%
--   3 windows  30% each, the row 90%
--   4 windows  the row 120%, past the edges
--   5+         30% more each
--
-- A sideways swipe with `scroll_fingers` fingers scrolls the row, however many windows it has.
-- A row narrower than the view goes from one edge of it to the other; a wider one goes far
-- enough to bring its leftmost or rightmost window to the center.

return {
  -- Lay canvas Working mode out as the row. Off: dwindle, on the glasses and the laptop.
  enabled = true,

  -- The row on the laptop too, at the glasses' window widths. Off: dwindle on the laptop.
  laptop = true,

  -- How wide a window is when it is the only one on the workspace.
  single_window_width = 0.40,

  -- How wide each window is once there are two or more. A window you resize by hand keeps the
  -- width you gave it instead.
  window_width = 0.30,

  -- At most this many windows on top of each other in one column.
  max_stack = 2,

  -- Where a new window goes:
  --   "aspect"  like dwindle: under the focused window when that one is taller than wide and
  --             its column has room, otherwise in a new column beside it. A 30% window on the
  --             glasses is wider than tall, so with the defaults every new window is a new column
  --   "column"  always a new column beside the focused window; stack two by moving one onto the
  --             other
  new_window = "aspect",

  -- Fingers for the scrolling swipe. Three leaves two-finger scrolling to the apps; three fingers
  -- up still opens the Map and down still returns. Two or fewer are refused: they are app scrolling.
  scroll_fingers = 3,

  -- How far the row moves per finger movement. At 1.0 a comfortable swipe moves it about one
  -- window; 2.0 twice as far.
  scroll_speed = 1.0,

  -- On lifting the fingers, settle on a stop: the row centered, a window centered, or the row as
  -- far as it goes either way. A short swipe (2% of the view) is enough to move on to the next
  -- stop in that direction; a shorter one goes back.
  snap_to_center = true,

  -- Focusing a window that is off screen, from the keyboard or a new window opening, scrolls
  -- the row to show it.
  follow_focus = true,

  -- The bar's left and right widgets move in beside the clock while the glasses are plugged in,
  -- on every screen, with a 24 px spacer either side of it, and notifications show under the
  -- clock instead of top-right. They go back when the glasses are unplugged; a change you make
  -- to the bar meanwhile is kept. `omarchy-canvas bar glasses` / `bar laptop` does the same by
  -- hand, to try it on the laptop. Off: the bar and notifications stay as they are.
  center_bar = true,

  -- With the widgets gathered (center_bar), the bar shows only around them, as an island with
  -- round ends, and the dotted ground carries on up either side of it. Off: the bar
  -- stays a full-width strip.
  island = true,

  -- The ground (behind canvas workspaces, the Map, and either side of the island) is pure black
  -- on the glasses, with bigger, brighter dots further apart that fade out toward the screen's
  -- edges (at the top over a short distance, through the bar's height, beside its island),
  -- whatever the theme: black pixels stay unlit and
  -- see-through on XREAL glasses, so a light theme's ground would light up everything behind your
  -- windows. Off: the theme's ground, as on the laptop.
  dark_ground = true,
}
