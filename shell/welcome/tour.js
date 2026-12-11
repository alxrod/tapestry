.pragma library
// The guided tour's steps and how the desktop's events move it on. Pure: Welcome.qml feeds it
// Hyprland's events and Coach.qml draws what it returns; tests/welcome_tour_test.mjs runs it
// under node. The events come from the tapestry plugin (src/tour_events.hpp).

// A window address as hyprctl writes it (0x...) or as events carry it: lower-case, no 0x.
function addr(a) { return String(a || "").toLowerCase().replace(/^0x/, "") }

// The data of a "tapestry>>..." event as an object.
function parseTapestry(data) {
  var f = String(data || "").split(",")
  var ev = { kind: f[0], ws: Number(f[1]) }
  if (ev.kind === "map-close") {
    ev.how = f[2] || ""
    ev.windows = f.slice(3).map(addr)
  } else if (ev.kind === "card-moved") {
    ev.window = addr(f[2])
  }
  return ev
}

// The tour starts in the Map (Welcome.qml opens it, then the practice windows straight into it as
// cards) and ends in focus mode. map: needs the Map. target: practice windows the plugin outlines, each with its
// number. button: a step finished by a button, not a gesture; the last one ends the tour.
var STEPS = [
  { id: "pan", map: true, button: "", target: [1, 2, 3],
    text: "This is the Map: every window on this workspace is a card on one big canvas. Pan and scroll around it: move three fingers in any direction, scroll with the mouse wheel, or drag the empty ground with a mouse.",
    alt: "If the Map isn't showing, swipe three fingers up or press SUPER+E." },
  { id: "move", map: true, button: "", target: [1, 2, 3],
    text: "Drag the top of any window to move it somewhere else on the Map.",
    alt: "Grab it by its title bar." },
  { id: "pick", map: true, button: "", target: [1, 2, 3],
    text: "Click any one of the 3 windows to work on it. You leave the Map with only that window, in focus mode.",
    alt: "" },
  { id: "pick-other", map: true, button: "", target: [1, 2, 3],
    text: "You can work on any window this way. Open the Map again (three fingers up, or SUPER+E) and click a different one.",
    alt: "" },
  { id: "multi", map: true, button: "", target: [1, 2, 3],
    text: "Now take several at once: open the Map, then drag a box across two or more windows from the empty ground (right-drag with a mouse), or hold SUPER and click each of them (SUPER+A picks them all).",
    alt: "With SUPER, let go of it once you've picked them." },
  { id: "fullscreen", map: false, button: "", target: [],
    text: "This is focus mode with several windows. The standard dwindle key bindings for Omarchy work here: press SUPER+F to make the focused window full screen, then SUPER+F again to bring it back.",
    alt: "Click a window first to focus it." },
  { id: "stack", map: false, button: "", target: [],
    text: "Press SUPER+J to stack the focused window with the one beside it, one above the other. SUPER+J again puts them back side by side.",
    alt: "" },
  { id: "swipe", map: false, button: "", target: [1, 2, 3],
    text: "Swipe three fingers side to side to move between the windows in focus mode.",
    alt: "Or press SUPER+arrow keys." },
  { id: "done", map: false, button: "Finish tour", target: [],
    text: "That's the tour: pick windows in the Map, work on them in focus mode. Finish tour closes the practice windows and brings this welcome window back in focus mode.",
    alt: "SUPER+E opens the Map any time." }
]

function copy(s) { return JSON.parse(JSON.stringify(s)) }

// A tour over the practice windows ({1: address, 2: ..., 3: ...}) on workspace ws (0 or
// undefined: events from any workspace count).
function start(practice, mapAvailable, ws) {
  var p = {}
  for (var n in practice) p[n] = addr(practice[n])
  var t = { index: 0, practice: p, ws: Number(ws) || 0, skipMap: !mapAvailable, hint: "", picked: 0 }
  while (t.skipMap && STEPS[t.index].map) t.index++
  return t
}

function current(s) { return STEPS[s.index] }

// The next step (also Skip), past the Map steps when there is no Map.
function next(s) {
  var t = copy(s)
  var i = t.index + 1
  while (i < STEPS.length - 1 && t.skipMap && STEPS[i].map) i++
  t.index = Math.min(i, STEPS.length - 1)
  t.hint = ""
  return t
}

// Which practice window an address is, or 0.
function numberOf(s, a) {
  a = addr(a)
  for (var n in s.practice) if (s.practice[n] === a) return Number(n)
  return 0
}

// A phrase for the windows an event took: "window 2", "windows 1 and 3", "window 1 and another
// window", "windows 1, 3 and 2 other windows", "another window". "" for none.
function names(s, windows) {
  var nums = []
  var others = 0
  for (var i = 0; i < windows.length; i++) {
    var n = numberOf(s, windows[i])
    if (n) nums.push(String(n)); else others++
  }
  nums.sort()
  var parts = nums.slice()
  if (others === 1) parts.push("another window")
  else if (others > 1) parts.push(others + " other windows")
  if (parts.length === 0) return ""
  var list = parts.length === 1 ? parts[0]
    : parts.slice(0, -1).join(", ") + " and " + parts[parts.length - 1]
  if (nums.length === 0) return list
  return (windows.length === 1 ? "window " : "windows ") + list
}

function sameSet(s, windows, numbers) {
  if (windows.length !== numbers.length) return false
  for (var i = 0; i < numbers.length; i++)
    if (windows.indexOf(s.practice[numbers[i]]) === -1) return false
  return true
}

// The windows include these practice windows (and maybe others).
function hasAll(s, windows, numbers) {
  for (var i = 0; i < numbers.length; i++)
    if (windows.indexOf(s.practice[numbers[i]]) === -1) return false
  return true
}

// The one practice window a single pick took, or 0. A SUPER pick of one window counts: opening the
// Map with SUPER+E and clicking a card before letting go of SUPER picks it, and letting go takes
// it to focus mode, just as a click would.
function pickedOne(s, ev) {
  if (ev.kind !== "map-close" || (ev.how !== "pick" && ev.how !== "super-pick") || ev.windows.length !== 1) return 0
  return numberOf(s, ev.windows[0])
}

// How many practice windows the event's windows include.
function practiceCount(s, windows) {
  var n = 0
  for (var i = 0; i < windows.length; i++) if (numberOf(s, windows[i])) n++
  return n
}

function finishes(s, ev) {
  switch (current(s).id) {
  case "pan": return ev.kind === "map-pan"
  case "move": return ev.kind === "card-moved" && numberOf(s, ev.window) !== 0
  case "pick": return pickedOne(s, ev) !== 0
  case "pick-other": return pickedOne(s, ev) !== 0 && pickedOne(s, ev) !== s.picked
  case "multi": return ev.kind === "map-close" && (ev.how === "marquee" || ev.how === "super-pick")
    && practiceCount(s, ev.windows) >= 2
  case "fullscreen": return ev.kind === "row-full-width"
  case "stack": return ev.kind === "row-stack"
  case "swipe": return ev.kind === "row-scroll"
  }
  return false
}

// What to say when an event didn't finish the step; "" when it was on the way (opening the Map
// in a step that starts by opening it, say).
function hintFor(s, ev) {
  var step = current(s).id
  if (step === "move" && ev.kind === "card-moved")
    return "That was another window. Drag one of the numbered practice windows by its top."
  if (ev.kind !== "map-close") return ""
  if (step === "pan" || step === "move")
    return "The Map closed. Open it again: three fingers up, or SUPER+E."
  if (step !== "pick" && step !== "pick-other" && step !== "multi") return ""
  if (ev.how === "dismiss") return "You left the Map without picking anything. Open the Map and try again."
  if (ev.how === "launch") return "That opened an app. Open the Map and try again."
  if (ev.how === "notification") return "That opened a notification's window. Open the Map and try again."
  var took = names(s, ev.windows)
  var phrase = took === "" ? "That didn't take any windows." : "That took " + took + "."
  if (step === "pick") return phrase + " Open the Map and click just one of the numbered windows."
  if (step === "pick-other") {
    if (pickedOne(s, ev) === s.picked) return "That's window " + s.picked + " again. Open the Map and click a different one."
    return phrase + " Open the Map and click just one window, a different one this time."
  }
  if (ev.how === "pick") return phrase + " Open the Map, then drag a box across two or more windows (right-drag with a mouse), or hold SUPER while you click them."
  return phrase + " Open the Map and take at least two of the numbered windows."
}

var KINDS = ["map-open", "map-close", "map-pan", "card-moved", "row-scroll", "row-full-width", "row-stack"]

// The tour after a parsed tapestry event. Anything else (focus changes, other workspaces) leaves
// the tour, and its hint, as it was.
function advance(s, ev) {
  if (KINDS.indexOf(ev.kind) === -1) return s
  if (s.ws && ev.ws !== s.ws) return s
  // Until all three practice windows are known, row scrolls are just them opening.
  if (!s.practice[1] || !s.practice[2] || !s.practice[3]) return s
  if (finishes(s, ev)) {
    var done = next(s)
    if (current(s).id === "pick") done.picked = pickedOne(s, ev)
    return done
  }
  var t = copy(s)
  if (ev.kind === "map-open") t.hint = ""
  var hint = hintFor(t, ev)
  if (hint !== "") t.hint = hint
  return t
}

// What the plugin should outline for this step (`hyprctl tapestry-tour-highlight`): each target
// practice window that is known, labelled with its number, as "ADDR=N;ADDR=N". "" for none.
function highlights(s) {
  if (!s) return ""
  var step = current(s), parts = []
  for (var i = 0; i < step.target.length; i++) {
    var n = step.target[i]
    if (s.practice[n]) parts.push(s.practice[n] + "=" + n)
  }
  return parts.join(";")
}

// The last step: its button ends the tour.
function isLast(s) { return s.index === STEPS.length - 1 }

// The welcome window's size (Welcome.qml) on a screen of sw x sh logical px with the glasses' safe
// area `safe` ({left, top, right, bottom}; all 0 elsewhere): about two thirds of the width inside
// the safe area (kWelcomeShare), which it asks for as its minimum width so a tapestry's row gives
// its column that much even beside another window; and about two thirds of the height inside the
// safe area (kWelcomeHeightShare), up to kWelcomeMaxHeight. The height leaves room for the bar and
// the gaps, which the screen's size doesn't count: asking for nearly all of it (776 of a laptop's
// 800, in a row 750 tall) ran the window over the top of the screen. The checklist lists only what
// the user can act on, so it fits; the page scrolls if it doesn't. It depends on the screen only,
// not on how tall the page measures while it loads. Never under 420 x 360.
var kWelcomeShare = 0.65
var kWelcomeHeightShare = 0.7
var kWelcomeMaxHeight = 600
function windowSize(sw, sh, safe) {
  var s = safe || {}
  var l = Number(s.left) || 0, r = Number(s.right) || 0, t = Number(s.top) || 0, b = Number(s.bottom) || 0
  var usableW = sw - l - r
  var w = Math.max(420, Math.min(usableW, Math.round(usableW * kWelcomeShare)))
  var h = Math.max(360, Math.min(kWelcomeMaxHeight, Math.round((sh - t - b) * kWelcomeHeightShare)))
  return { width: w, height: h }
}

// Whether the welcome window shows: while its panel is open, never during the tour (Take the tour
// dismisses it; it comes back when the tour ends), and only once the checklist's first read has
// landed or the wait for it is over.
function windowShown(opened, touring, loaded, waited) {
  return !!opened && !touring && (!!loaded || !!waited)
}
