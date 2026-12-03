// Runs shell/welcome/tour.js (a QML JS library) under node and walks the guided tour.
// Usage: node tests/welcome_tour_test.mjs
import fs from "node:fs"
import vm from "node:vm"

const src = fs.readFileSync(new URL("../shell/welcome/tour.js", import.meta.url), "utf8")
  .replace(/^\.pragma library\s*$/m, "")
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

// The keyboard way to scroll: focus moving to another practice window.
let k = T.next(T.start(practice, true))
k = T.advance(k, { kind: "focus", window: "0xa" })
check("focusing the first practice window doesn't count yet", id(k) === "scroll")
k = T.advance(k, { kind: "focus", window: "0xb" })
check("focus moving to another practice window scrolls", id(k) === "open")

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
