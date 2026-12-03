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
s = T.next(s)
check("then scrolling the row", id(s) === "scroll")
s = T.advance(s, ev("map-open,3"))
check("other events leave a step alone, quietly", id(s) === "scroll" && s.hint === "")
s = T.advance(s, ev("row-scroll,3"))
check("a row swipe scrolls", id(s) === "open")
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
check("a one-card box arrives as a pick and says two or more", id(s) === "marquee" && /two or more/.test(s.hint))
s = T.advance(s, ev("map-close,3,marquee,b"))
check("a one-window marquee isn't enough", id(s) === "marquee" && /two or more/.test(s.hint))
s = T.advance(s, ev("map-close,3,marquee,b,c"))
check("a marquee across two cards", id(s) === "dismiss")
s = T.advance(s, ev("map-close,3,pick,b"))
check("picking in the dismiss step says to swipe down", id(s) === "dismiss" && /down/.test(s.hint))
s = T.advance(s, ev("map-close,3,dismiss,b"))
check("dismissing ends the tour", id(s) === "done")

// Focus changes (the mouse passing over windows) never drive the tour or touch its hint.
let k = T.next(T.start(practice, true))
k = T.advance(k, ev("map-close,3,pick,a"))
k.hint = "kept"
k = T.advance(k, { kind: "focus", window: "b" })
check("a focus event is ignored, hint and all", id(k) === "scroll" && k.hint === "kept")

// Events from another workspace are ignored.
let w = T.next(T.start(practice, true, 3))
w = T.advance(w, ev("row-scroll,7"))
check("another workspace's row-scroll doesn't count", id(w) === "scroll")
w = T.advance(w, ev("row-scroll,3"))
check("this workspace's row-scroll does", id(w) === "open")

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
h = T.advance(T.next(T.start(practice, true)), ev("map-close,3,dismiss"))
check("a dismiss in scroll says nothing", id(h) === "scroll" && h.hint === "")
h = T.advance(inStep("done"), ev("map-close,3,launch"))
check("a launch in done says nothing", id(h) === "done" && h.hint === "")
h = T.advance(inStep("pan"), ev("map-close,3,dismiss"))
h = T.advance(h, ev("map-open,3"))
check("opening the Map clears a stale hint", id(h) === "pan" && h.hint === "")

// Row scrolls before every practice window is known are just them opening.
let e = T.next(T.start({}, true, 3))
e = T.advance(e, ev("row-scroll,3"))
check("no practice windows yet: ignored", id(e) === "scroll")
e.practice = { 1: "a", 2: "b", 3: "c" }
e = T.advance(e, ev("row-scroll,3"))
check("all three known: counts", id(e) === "open")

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
check("every step has a button string", [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10].every((i) => {
  const x = T.start(practice, true); x.index = i; return typeof T.current(x).button === "string"
}))

// Without the Map: only the row steps and the end.
let m = T.start(practice, false)
m = T.next(m)
check("without the Map: scrolling", id(m) === "scroll")
m = T.advance(m, ev("row-scroll,3"))
check("without the Map: then done", id(m) === "done")

// Skip moves on like a finished step.
check("skip is next", id(T.next(T.next(T.start(practice, true)))) === "open")

// Targets: practice numbers a step points at.
check("the move step points at card 2", T.current(T.next(T.next(T.next(T.next(T.start(practice, true)))))).target.join() === "2")

console.log(fail ? "welcome tour checks FAILED" : "welcome tour checks passed")
process.exit(fail)
