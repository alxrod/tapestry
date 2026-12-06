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

// The tour starts in the Map and ends in Working mode. map: needs the Map. target: practice
// windows the coach points at. button: a step finished by a button, not a gesture.
var STEPS = [
  { id: "intro", map: true, button: "Next", target: [],
    text: "Tapestry has two modes. The Map shows every window on this workspace as a card, and you pick the ones to work with. Working mode lays those out as a row. The tour starts in the Map.",
    alt: "" },
  { id: "open", map: true, button: "", target: [],
    text: "Swipe three fingers up to open the Map: the three practice windows become cards.",
    alt: "Or press SUPER+E." },
  { id: "pan", map: true, button: "", target: [],
    text: "Pan the Map: move three fingers in any direction.",
    alt: "Or use the mouse wheel." },
  { id: "move", map: true, button: "", target: [2],
    text: "Drag card 2 somewhere new by its title.",
    alt: "" },
  { id: "pick", map: true, button: "", target: [1],
    text: "Click card 1. You leave the Map with only window 1.",
    alt: "" },
  { id: "reopen", map: true, button: "", target: [],
    text: "Open the Map again.",
    alt: "Three fingers up, or SUPER+E." },
  { id: "shift", map: true, button: "", target: [1, 3],
    text: "Hold Shift, click cards 1 and 3, then let go of Shift. Both come back as a row.",
    alt: "Click a picked card again to take it back out." },
  { id: "marquee", map: true, button: "", target: [1, 2, 3],
    text: "Open the Map, then drag a box on the empty ground across all three cards. Letting go takes them all.",
    alt: "Start the drag on the dotted ground, not on a card." },
  { id: "dismiss", map: true, button: "", target: [],
    text: "Open the Map, then swipe three fingers down. You leave without changing what's open.",
    alt: "Or press Esc or SUPER+E." },
  { id: "working", map: false, button: "Next", target: [],
    text: "This is Working mode: your windows side by side as a row of columns. When they don't all fit, the row scrolls sideways.",
    alt: "" },
  { id: "scroll", map: false, button: "", target: [1, 2, 3],
    text: "Swipe three fingers sideways to scroll the row.",
    alt: "Or move between the windows with SUPER+arrow keys." },
  { id: "done", map: false, button: "Close practice windows", target: [],
    text: "That's the tour. Also worth knowing: SUPER+F makes a window full width, SUPER+J stacks two in a column, SUPER+Z undoes a Map change, and Tab shows the next window in a stack.",
    alt: "" }
]

function copy(s) { return JSON.parse(JSON.stringify(s)) }

// A tour over the practice windows ({1: address, 2: ..., 3: ...}) on workspace ws (0 or
// undefined: events from any workspace count).
function start(practice, mapAvailable, ws) {
  var p = {}
  for (var n in practice) p[n] = addr(practice[n])
  var t = { index: 0, practice: p, ws: Number(ws) || 0, skipMap: !mapAvailable, hint: "" }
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

function finishes(s, ev) {
  switch (current(s).id) {
  case "scroll": return ev.kind === "row-scroll"
  case "open": case "reopen": return ev.kind === "map-open"
  case "pan": return ev.kind === "map-pan"
  case "move": return ev.kind === "card-moved" && ev.window === s.practice[2]
  case "pick": return ev.kind === "map-close" && ev.how === "pick" && sameSet(s, ev.windows, [1])
  case "shift": return ev.kind === "map-close" && ev.how === "shift-pick" && sameSet(s, ev.windows, [1, 3])
  case "marquee": return ev.kind === "map-close" && ev.how === "marquee" && hasAll(s, ev.windows, [1, 2, 3])
  case "dismiss": return ev.kind === "map-close" && ev.how === "dismiss"
  }
  return false
}

// What to say when an event didn't finish the step; "" when it was on the way (opening the Map
// in a step that starts by opening it, say).
function hintFor(s, ev) {
  var step = current(s).id
  if (step === "move" && ev.kind === "card-moved") {
    var n = numberOf(s, ev.window)
    return "That was " + (n ? "card " + n : "another card") + ". Drag card 2."
  }
  if (ev.kind !== "map-close") return ""
  if (step === "pan" || step === "move")
    return "The Map closed. Open it again: three fingers up, or SUPER+E."
  if (step === "pick" || step === "shift" || step === "marquee") {
    if (ev.how === "dismiss") return "You left the Map without picking anything. Open the Map and try again."
    if (ev.how === "launch") return "That opened an app. Open the Map and try again."
  }
  var took = names(s, ev.windows)
  var phrase = took === "" ? "That didn't take any windows." : "That took " + took + "."
  switch (step) {
  case "pick":
    return phrase + " Open the Map and click only card 1."
  case "shift":
    if (ev.how !== "shift-pick")
      return "Hold Shift while you click the cards, and let go of it at the end. Open the Map and try again."
    return phrase + " Open the Map, hold Shift and click cards 1 and 3."
  case "marquee":
    if (ev.how === "shift-pick") return "Without Shift this time: open the Map and drag on the empty ground."
    if (ev.how === "marquee") return phrase + " Open the Map and drag across all three cards."
    return "That was a click on a card, or a box around only one card. Open the Map and drag across all three cards from the dotted ground."
  case "dismiss":
    if (ev.how === "launch") return "That opened an app. Open the Map again and swipe three fingers down."
    return "That picked windows. Open the Map again and swipe three fingers down."
  }
  return ""
}

var KINDS = ["map-open", "map-close", "map-pan", "card-moved", "row-scroll"]

// The tour after a parsed tapestry event. Anything else (focus changes, other workspaces) leaves
// the tour, and its hint, as it was.
function advance(s, ev) {
  if (KINDS.indexOf(ev.kind) === -1) return s
  if (s.ws && ev.ws !== s.ws) return s
  // Until all three practice windows are known, row scrolls are just them opening.
  if (!s.practice[1] || !s.practice[2] || !s.practice[3]) return s
  if (finishes(s, ev)) return next(s)
  var t = copy(s)
  if (ev.kind === "map-open") t.hint = ""
  var hint = hintFor(t, ev)
  if (hint !== "") t.hint = hint
  return t
}
