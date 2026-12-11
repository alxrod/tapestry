-- tapestry: how things look while XREAL glasses are plugged in.
--
-- Focus mode tiles the windows you picked in the Map as the row described here, on the glasses
-- and on the laptop alike (`laptop`). Normal workspaces (dwindle, scrolling, floating) and the
-- Map itself are never changed by this file. The bar's widgets gather beside the clock (the last
-- setting).
--
-- `tapestry enable` copies this file to ~/.config/hypr/tapestry-glasses.lua when you don't
-- have one yet. Edit that copy; Hyprland reloads it when you save. A setting you leave out, or
-- delete the copy, and the defaults below apply.
--
-- Moving windows in the row: SUPER+SHIFT+arrows swaps with the neighbor, as in Omarchy. Hyprland's
-- move in a direction, hl.dsp.window.move({ direction = "l" }) (not bound by Omarchy), takes a
-- window out of a shared column into one of its own, or into the neighbor's when it has room.
-- hl.dsp.layout("center") centers the focused window, "reset-width" undoes a resize by hand.
--
-- Windows sit side by side in columns. Widths are fractions of each screen's usable width,
-- inside Omarchy's outer gaps: 1.0 is the whole view. Each screen has a default width and a full
-- width. A window alone gets full width; from two on, every window gets the default width while
-- they all fit, and the minimum width once they don't, past the edges of the view if need be
-- (the row then scrolls). SUPER+F gives
-- a window full width beside others too. A width you set by hand is kept as a multiple of the
-- default, so it grows or shrinks with the screen. A window keeps SUPER+F or its hand-set width
-- when you pick it in the Map again.
--
-- A window doesn't keep its pixel width between the glasses and the laptop: it keeps how it is
-- sized, so two windows at 40% each on the glasses are a 50/50 split on the laptop, and a full
-- width window is half the glasses or all of the laptop.
--
-- With the defaults:
--                glasses              laptop
--   1 window     50% (full width)     100% (full width)
--   2 windows    40% each, row 80%    50% each
--   3 windows    30% each, row 90%    50% each, row 150%
--   4 windows    30% each, row 120%   50% each, row 200%
--
-- Leaving the Map, the row opens on the stop nearest where the windows you picked sat across it:
-- pick cards on the right of the Map and the row opens on a stop toward the right. A window alone
-- opens centered.
--
-- A sideways swipe with `scroll_fingers` fingers scrolls the row, however many windows it has.
-- A row narrower than the view goes from one edge of it to the other; a wider one goes far
-- enough to bring its leftmost or rightmost window to the center.

return {
  -- Lay focus mode out as the row. Off: dwindle, on the glasses and the laptop.
  enabled = true,

  -- The row on the laptop too, at the laptop's widths below. Off: dwindle on the laptop.
  laptop = true,

  -- On the glasses: how wide each window is once there are two or more...
  width = 0.40,
  -- ...how wide once that many no longer fit the view (three or more at 40%)...
  min_width = 0.30,
  -- ...and full width: a window alone, or one made full width with SUPER+F.
  full_width = 0.50,

  -- The same on the laptop: two windows split it in half, more scroll at half each, and a window
  -- alone fills it.
  laptop_width = 0.50,
  laptop_min_width = 0.50,
  laptop_full_width = 1.0,

  -- At most this many windows on top of each other in one column.
  max_stack = 2,

  -- Where a new window goes:
  --   "aspect"  like dwindle: under the focused window when that one is taller than wide and
  --             its column has room, otherwise in a new column beside it. A 40% window on the
  --             ultrawide glasses is wider than tall, so there every new window is a new column.
  --             On the laptop a window you open always gets a column of its own
  --   "column"  always a new column beside the focused window; stack two by moving one onto the
  --             other
  new_window = "aspect",

  -- Fingers for the scrolling swipe. Three leaves two-finger scrolling to the apps; three fingers
  -- up still opens the Map and down still returns. Two or fewer are refused: they are app scrolling.
  scroll_fingers = 3,

  -- How far the row moves per finger movement. At 1.0 a comfortable swipe moves it about one
  -- window; 2.0 twice as far.
  scroll_speed = 1.0,

  -- On lifting the fingers, settle on a stop. On the glasses: a window centered, or halfway between
  -- two windows (the line between them centered). On the laptop: two windows side by side, one
  -- against each edge, so a swipe moves the row on by one window. A short swipe (2% of the view)
  -- is enough to move on to the next stop in that direction; a shorter one goes back. Leaving the
  -- Map, the row opens on a stop too. Off: the row stays wherever the fingers leave it, and opens
  -- exactly where the Map had its windows.
  snap_to_center = true,

  -- Focusing a window that is off screen, from the keyboard, a click or a new window opening,
  -- scrolls the row to show it. The pointer only passing over a window doesn't.
  follow_focus = true,

  -- While the glasses are plugged in, the bar's left and right widgets move in beside the clock
  -- on every screen, with a 24 px spacer either side of it, notifications show under the clock,
  -- and the desktop switches to Omarchy's light Lupine theme (or its dark Vantablack, chosen with
  -- `tapestry glasses-theme dark` or Tapestry > Dark Glasses Theme in the Omarchy menu, or your
  -- own with `tapestry glasses-theme laptop`; that choice is not a setting here). Taking the glasses off keeps the theme; unplugging them gives
  -- back the bar and the theme you had. A change you make to the bar meanwhile is kept.
  -- `tapestry bar glasses` / `bar laptop` does the same by hand.

  -- With the widgets gathered, the bar shows only around them, as an island with
  -- round ends, and the dotted ground carries on up either side of it. Off: the bar
  -- stays a full-width strip. With `tapestry glasses-theme laptop` it stays one whatever this says.
  island = true,

  -- The ground (behind tapestries, the Map, and either side of the island) is pure black
  -- on the glasses, with bigger, brighter dots further apart that fade out toward the screen's
  -- edges (at the top over a short distance, through the bar's height, beside its island),
  -- whatever the theme: black pixels stay unlit and
  -- see-through on XREAL glasses, so a light theme's ground would light up everything behind your
  -- windows. Off: the theme's plain ground. With `tapestry glasses-theme laptop` the glasses show
  -- the laptop's wallpaper ground whatever this says.
  dark_ground = true,
}
