-- omarchy-canvas: how things look while XREAL glasses are plugged in.
--
-- Working mode tiles the windows you picked in the Map. On the laptop that is dwindle; on the
-- glasses it is the row described here. Normal workspaces (dwindle, scrolling, floating) and the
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
-- whole view. Windows sit side by side in columns. Leaving the Map, the row opens where the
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
  -- Lay canvas Working mode out this way on the glasses. Off: dwindle, as on the laptop.
  enabled = true,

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
}
