// Runs shell/welcome/tour.js (a QML JS library) under node and walks the guided tour.
// Usage: node tests/welcome_tour_test.mjs
import fs from "node:fs"
import vm from "node:vm"

// tour.js must keep to top-level var/function declarations so the vm context exposes them.
const raw = fs.readFileSync(new URL("../shell/welcome/tour.js", import.meta.url), "utf8")
if (raw.split("\n")[0] !== ".pragma library") {
  console.log("FAIL tour.js must start with the line `.pragma library`")
  process.exit(1)
}
const src = raw.replace(/^\.pragma library\s*$/m, "")
const T = {}
vm.createContext(T)
vm.runInContext(src, T)

let fail = 0
function check(name, ok) {
  console.log((ok ? "ok   " : "FAIL ") + name)
  if (!ok) fail = 1
}
const ev = (data) => T.parseTapestry(data)
const id = (s) => T.current(s).id

const parsed = ev("map-close,3,super-pick,0xAB,cd")
check("parse map-close", parsed.kind === "map-close" && parsed.ws === 3 && parsed.how === "super-pick"
  && parsed.windows.join(" ") === "ab cd")
check("parse card-moved", ev("card-moved,3,0xFF").window === "ff")
check("addr strips 0x and lower-cases", T.addr("0xABc") === "abc")

const practice = { 1: "0xa", 2: "b", 3: "c" }
// The tour in its order: Map steps first (pan, move, pick, pick another, several), then focus mode
// (full screen, stacking, swiping), then a last step whose button ends it. No omnibar step: the owner
// left the omnibar out of the onboarding.
check("the steps, in order", T.STEPS.map((x) => x.id).join(" ")
  === "pan move pick pick-other multi fullscreen stack swipe done")
check("the tour never mentions the omnibar", T.STEPS.every((x) => !/omnibar|SUPER\+SPACE/i.test(x.text + x.alt)))
check("every step has a button string", T.STEPS.every((x) => typeof x.button === "string"))
check("every Map step comes before every focus mode step",
  T.STEPS.slice(T.STEPS.findIndex((x) => !x.map)).every((x) => !x.map))
check("the tour says focus mode, never Working mode",
  T.STEPS.every((x) => !/[Ww]orking mode/.test(x.text + x.alt)) && T.STEPS.some((x) => /focus mode/.test(x.text)))
check("full screen and stacking are named as Omarchy's dwindle keys",
  /standard dwindle key bindings for Omarchy/.test(T.STEPS[5].text) && /SUPER\+F/.test(T.STEPS[5].text)
  && /SUPER\+J/.test(T.STEPS[6].text))

let s = T.start(practice, true)
check("starts in the Map, panning", id(s) === "pan" && T.current(s).map)
s = T.advance(s, ev("map-open,3"))
check("the Map opening for it changes nothing", id(s) === "pan" && s.hint === "")
s = T.advance(s, ev("row-scroll,3"))
check("other events leave a step alone, quietly", id(s) === "pan" && s.hint === "")
s = T.advance(s, ev("map-pan,3"))
check("panning", id(s) === "move")
s = T.advance(s, ev("card-moved,3,ff"))
check("moving a window that isn't a practice one says so", id(s) === "move" && /another window/.test(s.hint))
s = T.advance(s, ev("card-moved,3,c"))
check("moving any practice window by its top", id(s) === "pick" && s.hint === "")
s = T.advance(s, ev("map-close,3,super-pick,a,b"))
check("taking two in the pick step says one", id(s) === "pick" && /windows 1 and 2\./.test(s.hint) && /just one/.test(s.hint))
s = T.advance(s, ev("map-open,3"))
check("opening the Map again clears the hint", id(s) === "pick" && s.hint === "")
s = T.advance(s, ev("map-close,3,pick,b"))
check("clicking any one window: focus mode with it", id(s) === "pick-other" && s.picked === 2)
s = T.advance(s, ev("map-close,3,pick,b"))
check("the same window again says pick a different one", id(s) === "pick-other" && /window 2 again/.test(s.hint))
s = T.advance(s, ev("map-close,3,pick,0xA"))
check("a different window", id(s) === "multi")
s = T.advance(s, ev("map-close,3,pick,c"))
check("a single pick in the several step says box or SUPER", id(s) === "multi" && /box/.test(s.hint) && /SUPER/.test(s.hint))
s = T.advance(s, ev("map-close,3,marquee,c,zz"))
check("one practice window and a stranger isn't several", id(s) === "multi" && /at least two/.test(s.hint))
s = T.advance(s, ev("map-close,3,marquee,c,a"))
check("a box across two", id(s) === "fullscreen")
let superPick = T.advance(inStep("multi"), ev("map-close,3,super-pick,a,b,c"))
check("or SUPER-clicking them", id(superPick) === "fullscreen")
s = T.advance(s, ev("row-stack,3"))
check("stacking before full screen doesn't count yet", id(s) === "fullscreen" && s.hint === "")
s = T.advance(s, ev("row-full-width,3"))
check("SUPER+F", id(s) === "stack")
s = T.advance(s, ev("row-stack,3"))
check("SUPER+J", id(s) === "swipe")
s = T.advance(s, ev("map-close,3,dismiss"))
check("a dismiss while swiping says nothing", id(s) === "swipe" && s.hint === "")
s = T.advance(s, ev("row-scroll,3"))
check("a swipe in focus mode", id(s) === "done" && T.isLast(s) && T.current(s).button === "Finish tour")
check("the last step says Finish brings the welcome window back in focus mode",
  /Finish tour/.test(T.current(s).text) && /welcome window back in focus mode/.test(T.current(s).text))
s = T.advance(s, ev("row-scroll,3"))
check("the last step waits for its button", id(s) === "done")

// Focus changes (the mouse passing over windows) never drive the tour or touch its hint.
let k = T.start(practice, true)
k.hint = "kept"
k = T.advance(k, { kind: "focus", window: "b" })
check("a focus event is ignored, hint and all", id(k) === "pan" && k.hint === "kept")

// Events from another workspace are ignored.
let w = T.start(practice, true, 3)
w = T.advance(w, ev("map-pan,7"))
check("another workspace's pan doesn't count", id(w) === "pan")
w = T.advance(w, ev("map-pan,3"))
check("this workspace's does", id(w) === "move")

// Leaving the Map in ways the step didn't ask for.
function inStep(stepId) {
  let x = T.start(practice, true)
  for (let g = 0; id(x) !== stepId && g < 20; g++) x = T.next(x)
  return x
}
let h = T.advance(inStep("pick"), ev("map-close,3,dismiss"))
check("pick step + dismiss", id(h) === "pick" && /without picking anything/.test(h.hint))
h = T.advance(inStep("multi"), ev("map-close,3,launch"))
check("several step + launch", id(h) === "multi" && /opened an app/.test(h.hint))
h = T.advance(inStep("multi"), ev("map-close,3,notification"))
check("several step + notification", id(h) === "multi" && /notification/.test(h.hint))
h = T.advance(inStep("pan"), ev("map-close,3,dismiss"))
check("the Map closing during pan", id(h) === "pan" && /The Map closed/.test(h.hint))
h = T.advance(inStep("move"), ev("map-close,3,pick,a"))
check("the Map closing during move", id(h) === "move" && /The Map closed/.test(h.hint))
h = T.advance(inStep("pick-other"), ev("map-close,3,pick,a"))
check("skipping the first pick: any window counts next", id(h) === "multi")

// Hints only where they fit.
h = T.advance(inStep("fullscreen"), ev("map-close,3,launch"))
check("a launch in focus mode steps says nothing", id(h) === "fullscreen" && h.hint === "")
h = T.advance(inStep("pan"), ev("map-close,3,dismiss"))
h = T.advance(h, ev("map-open,3"))
check("opening the Map clears a stale hint", id(h) === "pan" && h.hint === "")

// Events before every practice window is known are just them opening.
let e = inStep("swipe")
e.practice = {}
e = T.advance(e, ev("row-scroll,3"))
check("no practice windows yet: ignored", id(e) === "swipe")
e.practice = { 1: "a", 2: "b", 3: "c" }
e = T.advance(e, ev("row-scroll,3"))
check("all three known: counts", id(e) === "done")

// Naming what a pick took.
h = T.advance(inStep("multi"), ev("map-close,3,super-pick,a,zz"))
check("a practice window and a stranger", /windows 1 and another window\./.test(h.hint))
h = T.advance(inStep("multi"), ev("map-close,3,super-pick,a,x,y"))
check("several others", /windows 1 and 2 other windows\./.test(h.hint))
h = T.advance(inStep("pick"), ev("map-close,3,pick"))
check("zero windows", /didn't take any windows/.test(h.hint))
h = T.advance(inStep("pick"), ev("map-close,3,super-pick,zz"))
check("one stranger", /took another window\./.test(h.hint))
h = T.advance(inStep("pick"), ev("map-close,3,super-pick,a"))
check("SUPER still held from SUPER+E: one window picked is a pick", id(h) === "pick-other" && h.picked === 1)

// Without the Map: only the focus mode steps.
let m = T.start(practice, false)
check("without the Map: starts with full screen", id(m) === "fullscreen")
m = T.next(T.next(m))
check("without the Map: scrolling", id(m) === "swipe")
m = T.advance(m, ev("row-scroll,3"))
check("without the Map: then the last step", id(m) === "done")

// Skip moves on like a finished step, and never past the last.
check("skip is next", id(T.next(T.start(practice, true))) === "move")
check("skip on the last stays there", id(T.next(inStep("done"))) === "done")

// What the plugin outlines: the step's known practice windows, each with its number.
check("highlights: the three practice windows", T.highlights(T.start(practice, true)) === "a=1;b=2;c=3")
const partial = T.start({ 2: "0xB" }, true)
check("highlights: only the windows known so far", T.highlights(partial) === "b=2")
check("highlights: none in a step that points at nothing", T.highlights(inStep("fullscreen")) === "")
check("highlights: none without a tour", T.highlights(null) === "")

// The welcome window's size: about two thirds of the width and of the height, so it stays inside
// a row under the bar.
const none = { left: 0, top: 0, right: 0, bottom: 0 }
let z = T.windowSize(1280, 800, none)
check("size: a laptop at 1.5x (1280x800 logical): 832 x 560", z.width === 832 && z.height === 560)
check("size: shorter than the laptop's row under the bar (750), unlike the 776 before", z.height < 750)
z = T.windowSize(1920, 1200, none)
check("size: a tall screen stops at 600", z.width === 1248 && z.height === 600)
z = T.windowSize(3072, 864, { left: 81, top: 53, right: 81, bottom: 53 })
check("size: inside the glasses' safe area",
  z.width === Math.round((3072 - 162) * 0.65) && z.height === Math.round((864 - 106) * 0.7))
z = T.windowSize(500, 300, none)
check("size: never under 420 x 360", z.width === 420 && z.height === 360)
z = T.windowSize(1280, 800, null)
check("size: no safe area known", z.width === 832 && z.height === 560)

// The welcome window shows while its panel is open, never during the tour, and once loaded.
check("shown: open and loaded", T.windowShown(true, false, true, false))
check("shown: open, the read still out, after the wait", T.windowShown(true, false, false, true))
check("shown: not before the read lands or the wait ends", !T.windowShown(true, false, false, false))
check("shown: Take the tour dismisses it", !T.windowShown(true, true, true, true))
check("shown: the tour over, it comes back", T.windowShown(true, false, true, false))
check("shown: never while the panel is closed", !T.windowShown(false, false, true, true))

console.log(fail ? "welcome tour checks FAILED" : "welcome tour checks passed")
process.exit(fail)
