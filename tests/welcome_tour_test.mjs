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

const parsed = ev("map-close,3,shift-pick,0xAB,cd")
check("parse map-close", parsed.kind === "map-close" && parsed.ws === 3 && parsed.how === "shift-pick"
  && parsed.windows.join(" ") === "ab cd")
check("parse card-moved", ev("card-moved,3,0xFF").window === "ff")
check("addr strips 0x and lower-cases", T.addr("0xABc") === "abc")

const practice = { 1: "0xa", 2: "b", 3: "c" }
let s = T.start(practice, true)
check("starts on the intro", id(s) === "intro" && T.current(s).button === "Next")
s = T.advance(s, ev("map-open,3"))
check("a gesture doesn't skip the intro", id(s) === "intro" && s.hint === "")
s = T.next(s)
check("then opening the Map", id(s) === "open")
s = T.advance(s, ev("row-scroll,3"))
check("other events leave a step alone, quietly", id(s) === "open" && s.hint === "")
s = T.advance(s, ev("map-open,3"))
check("opening the Map", id(s) === "pan")
s = T.advance(s, ev("map-pan,3"))
check("panning", id(s) === "move")
s = T.advance(s, ev("card-moved,3,c"))
check("moving the wrong card says which", id(s) === "move" && /card 3/.test(s.hint) && /card 2/.test(s.hint))
s = T.advance(s, ev("card-moved,3,b"))
check("moving card 2", id(s) === "pick")
s = T.advance(s, ev("map-close,3,pick,b"))
check("picking the wrong card", id(s) === "pick" && /card 1/.test(s.hint))
s = T.advance(s, ev("map-open,3"))
check("opening the Map again clears nothing but stays", id(s) === "pick")
s = T.advance(s, ev("map-close,3,pick,a"))
check("clicking card 1", id(s) === "reopen")
s = T.advance(s, ev("map-open,3"))
check("reopening", id(s) === "shift")
s = T.advance(s, ev("map-close,3,pick,a"))
check("a plain click in the Shift step says to hold Shift", id(s) === "shift" && /Shift/.test(s.hint))
s = T.advance(s, ev("map-close,3,shift-pick,a,b"))
check("the wrong Shift pick names what it took", id(s) === "shift" && /1 and 2/.test(s.hint))
s = T.advance(s, ev("map-close,3,shift-pick,c,a"))
check("Shift-picking 1 and 3, in any order", id(s) === "marquee")
s = T.advance(s, ev("map-close,3,shift-pick,b,c"))
check("a Shift pick in the marquee step says without Shift", id(s) === "marquee" && /[Ww]ithout Shift/.test(s.hint))
s = T.advance(s, ev("map-close,3,pick,b"))
check("a one-card box arrives as a pick and says all three", id(s) === "marquee" && /all three/.test(s.hint))
s = T.advance(s, ev("map-close,3,marquee,b"))
check("a one-window marquee isn't enough", id(s) === "marquee" && /all three/.test(s.hint))
s = T.advance(s, ev("map-close,3,marquee,b,c"))
check("two cards aren't enough and it says which it took", id(s) === "marquee"
  && /windows 2 and 3\./.test(s.hint) && /all three/.test(s.hint))
s = T.advance(s, ev("map-close,3,marquee,c,a,b"))
check("a marquee across all three cards", id(s) === "dismiss")
s = T.advance(s, ev("map-close,3,pick,b"))
check("picking in the dismiss step says to swipe down", id(s) === "dismiss" && /down/.test(s.hint))
s = T.advance(s, ev("map-close,3,dismiss,b"))
check("dismissing leaves the Map for Working mode", id(s) === "working" && T.current(s).button === "Next")
s = T.advance(s, ev("row-scroll,3"))
check("a row scroll as the Map closes doesn't skip ahead", id(s) === "working" && s.hint === "")
s = T.next(s)
check("then scrolling the row", id(s) === "scroll")
s = T.advance(s, ev("map-close,3,dismiss"))
check("a dismiss in scroll says nothing", id(s) === "scroll" && s.hint === "")
s = T.advance(s, ev("row-scroll,3"))
check("a row swipe ends the tour", id(s) === "done")

// Focus changes (the mouse passing over windows) never drive the tour or touch its hint.
let k = T.next(T.start(practice, true))
k.hint = "kept"
k = T.advance(k, { kind: "focus", window: "b" })
check("a focus event is ignored, hint and all", id(k) === "open" && k.hint === "kept")

// Events from another workspace are ignored.
let w = T.next(T.start(practice, true, 3))
w = T.advance(w, ev("map-open,7"))
check("another workspace's map-open doesn't count", id(w) === "open")
w = T.advance(w, ev("map-open,3"))
check("this workspace's map-open does", id(w) === "pan")

// Leaving the Map in ways the step didn't ask for.
function inStep(stepId) {
  let x = T.next(T.start(practice, true))
  for (let g = 0; id(x) !== stepId && g < 20; g++) x = T.next(x)
  return x
}
let h = T.advance(inStep("pick"), ev("map-close,3,dismiss"))
check("pick step + dismiss", id(h) === "pick" && /without picking anything/.test(h.hint))
h = T.advance(inStep("marquee"), ev("map-close,3,launch"))
check("marquee step + launch", id(h) === "marquee" && /opened an app/.test(h.hint))
h = T.advance(inStep("dismiss"), ev("map-close,3,launch"))
check("dismiss step + launch", id(h) === "dismiss" && /opened an app/.test(h.hint) && /down/.test(h.hint))
h = T.advance(inStep("pan"), ev("map-close,3,dismiss"))
check("the Map closing during pan", id(h) === "pan" && /The Map closed/.test(h.hint))
h = T.advance(inStep("move"), ev("map-close,3,pick,a"))
check("the Map closing during move", id(h) === "move" && /The Map closed/.test(h.hint))

// Hints only where they fit.
h = T.advance(inStep("done"), ev("map-close,3,launch"))
check("a launch in done says nothing", id(h) === "done" && h.hint === "")
h = T.advance(inStep("pan"), ev("map-close,3,dismiss"))
h = T.advance(h, ev("map-open,3"))
check("opening the Map clears a stale hint", id(h) === "pan" && h.hint === "")

// Row scrolls before every practice window is known are just them opening.
let e = inStep("scroll")
e.practice = {}
e = T.advance(e, ev("row-scroll,3"))
check("no practice windows yet: ignored", id(e) === "scroll")
e.practice = { 1: "a", 2: "b", 3: "c" }
e = T.advance(e, ev("row-scroll,3"))
check("all three known: counts", id(e) === "done")

// Naming what a pick took.
h = T.advance(inStep("pick"), ev("map-close,3,pick,b"))
check("one practice window: window 2", /took window 2\./.test(h.hint))
h = T.advance(inStep("shift"), ev("map-close,3,shift-pick,a,zz"))
check("a practice window and a stranger", /windows 1 and another window\./.test(h.hint))
h = T.advance(inStep("shift"), ev("map-close,3,shift-pick,a,c,x,y"))
check("several others", /windows 1, 3 and 2 other windows\./.test(h.hint))
h = T.advance(inStep("pick"), ev("map-close,3,pick"))
check("zero windows", /didn't take any windows/.test(h.hint))
h = T.advance(inStep("pick"), ev("map-close,3,pick,zz"))
check("one stranger", /took another window\./.test(h.hint))
check("every step has a button string", T.STEPS.length === 12 && T.STEPS.every((x) => typeof x.button === "string"))
check("every Map step comes before every Working mode step",
  T.STEPS.findIndex((x) => !x.map) > T.STEPS.length - 4 && T.STEPS.slice(T.STEPS.findIndex((x) => !x.map)).every((x) => !x.map))

// Without the Map: only the row steps and the end.
let m = T.start(practice, false)
check("without the Map: starts in Working mode", id(m) === "working")
m = T.next(m)
check("without the Map: scrolling", id(m) === "scroll")
m = T.advance(m, ev("row-scroll,3"))
check("without the Map: then done", id(m) === "done")

// Skip moves on like a finished step.
check("skip is next", id(T.next(T.next(T.start(practice, true)))) === "pan")

// Targets: practice numbers a step points at.
check("the move step points at card 2", T.current(inStep("move")).target.join() === "2")

console.log(fail ? "welcome tour checks FAILED" : "welcome tour checks passed")
process.exit(fail)
