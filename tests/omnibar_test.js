// The omnibar's logic outside Quickshell: node tests/omnibar_test.js
// The row ranking is the plain functions between the rank:begin and rank:end lines of
// Omnibar.qml; the agent check is the bash its agentCheck Process runs, here against fake
// Omarchy commands. Every strings.t() key must be in i18n/en.json.
"use strict"
const fs = require("fs")
const path = require("path")
const vm = require("vm")
const os = require("os")
const { execFileSync } = require("child_process")

const qml = fs.readFileSync(path.join(__dirname, "../shell/omnibar/Omnibar.qml"), "utf8")
const block = qml.match(/\/\/ rank:begin\n([\s\S]*?)\/\/ rank:end/)
if (!block) { console.log("FAIL: no rank:begin/rank:end block in Omnibar.qml"); process.exit(1) }
const rank = {}
vm.runInNewContext(block[1] + "\nout.rankRows = rankRows; out.wordCount = wordCount; out.oneLine = oneLine", { out: rank })

let failures = 0, checks = 0
function check(name, ok) {
  checks++
  if (!ok) { failures++; console.log("FAIL: " + name) }
}

const tier = 10000000                       // Omarchy 4.6's score scale
const opts = { strongScore: 20 * tier, strongPick: 0.5, askWords: 4 }
const row = (itemId, tierNo) => ({ itemId, score: tierNo * tier + 5 })
const ask = { itemId: "omnibar.ask" }, search = { itemId: "omnibar.search" }
function ids(rows, text, a, picks, extra) {
  const catalog = { "apps.firefox": row("apps.firefox", 30), "setup.wifi": row("setup.wifi", 40) }
  const o = Object.assign({ pickRow: k => catalog[k.id] }, opts, extra || {})
  return rank.rankRows(rows, text, ask, search, a, picks || [], o).map(r => r.itemId)
}

const demo = "Plan me a trip to New York next weekend. Find flights from Boston on Friday evening " +
  "and back on Sunday night, with trains as a fallback if the flights are too expensive or get " +
  "cancelled. Book somewhere to stay near the West Village. Find a couple of good restaurants " +
  "and a few bars near the hotel, one of them with live jazz on Saturday, and put it all in " +
  "an itinerary I can review, with prices, times and links, before anything is booked."
check("the demo prompt is about 80 words", rank.wordCount(demo) >= 75 && rank.wordCount(demo) <= 90)

// Weak stock matches, as a long sentence gets: words of it found in labels or descriptions.
const weak = [row("apps.maps", 40), row("setup.wifi", 45), row("apps.firefox", 50)]

check("demo prompt, no Jev: Ask first, Search second",
  ids(weak, demo, null).join() === "omnibar.ask,omnibar.search,apps.maps,setup.wifi,apps.firefox")
check("demo prompt, no stock matches at all: Ask first",
  ids([], demo, null)[0] === "omnibar.ask")
check("demo prompt, Jev failed (no destination): Ask first",
  ids(weak, demo, { text: demo, dest: "", picks: [] })[0] === "omnibar.ask")
check("a newline in the text counts as a word break",
  ids(weak, "book a table\nfor two tonight", null)[0] === "omnibar.ask")

check("labels show pasted lines on one line", rank.oneLine("book a table\nfor two\t tonight") === "book a table for two tonight")

check("fire: Firefox first (an app name being typed)",
  ids([row("apps.firefox", 2), row("apps.maps", 40)], "fire", null)[0] === "apps.firefox")
check("fire: Ask and Search stay last",
  ids([row("apps.firefox", 2), row("apps.maps", 40)], "fire", null).slice(-2).join() === "omnibar.ask,omnibar.search")
check("three words, no Jev: stock rows keep the lead",
  ids(weak, "turn on wifi", null)[0] === "apps.maps")
check("a sentence that names an app strongly: the app leads",
  ids([row("apps.firefox", 3)].concat(weak), "open firefox in a private window", null)[0] === "apps.firefox")

// Jev's answers keep their old order.
const act = { text: "connect to the office wifi please", dest: "act", picks: [{ id: "setup.wifi", p: 0.3 }] }
check("Jev says act: its best pick leads and Ask and Search go last",
  ids(weak, act.text, act, act.picks).join() === "setup.wifi,apps.maps,apps.firefox,omnibar.ask,omnibar.search")
const askAnswer = { text: demo, dest: "ask", picks: [] }
check("Jev says ask: Ask first",
  ids(weak, demo, askAnswer).join() === "omnibar.ask,omnibar.search,apps.maps,setup.wifi,apps.firefox")
const strongAsk = { text: demo, dest: "ask", picks: [{ id: "apps.firefox", p: 0.7 }] }
check("Jev says ask with a sure pick: the pick still ranks above Ask",
  ids(weak, demo, strongAsk, strongAsk.picks).slice(0, 2).join() === "apps.firefox,omnibar.ask")
check("Jev says search: Ask still above Search",
  ids(weak, "weather in boston tomorrow", { text: "x", dest: "search", picks: [] }).slice(0, 2).join() === "omnibar.ask,omnibar.search")
check("askWords is a setting", ids(weak, "turn on wifi", null, [], { askWords: 3 })[0] === "omnibar.ask")
check("every row appears once",
  new Set(ids(weak.concat([row("apps.maps", 40)]), demo, null)).size === ids(weak, demo, null).length)

// ---- the agent check ----
const check_src = qml.match(/id: agentCheck[\s\S]*?command: \["bash", "-lc", ([\s\S]*?)\]\n/)
check("Omnibar.qml has the agentCheck command", !!check_src)
const script = check_src ? JSON.parse("[" + check_src[1].replace(/\n\s*\+\s*/g, ",") + "]").join("") : "exit 1"
function agentState(fakes) {               // fakes: { command: script body } on an otherwise bare PATH
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), "omnibar-test-"))
  for (const [name, body] of Object.entries(fakes)) fs.writeFileSync(path.join(dir, name), "#!/bin/sh\n" + body + "\n", { mode: 0o755 })
  try {
    return execFileSync("bash", ["-c", script], { env: { PATH: dir + ":/usr/bin:/bin", HOME: dir } }).toString().trim()
  } finally { fs.rmSync(dir, { recursive: true }) }
}
check("no omarchy-agent-prompt: missing", agentState({}) === "missing")
check("no default agent set: unset", agentState({ "omarchy-agent-prompt": "", "omarchy-default-agent": "" }) === "unset")
check("a blank default agent: unset", agentState({ "omarchy-agent-prompt": "", "omarchy-default-agent": "echo '  '" }) === "unset")
check("claude: ready", agentState({ "omarchy-agent-prompt": "", "omarchy-default-agent": "echo claude" }) === "ready")
check("any other agent (mcode): ready", agentState({ "omarchy-agent-prompt": "", "omarchy-default-agent": "echo mcode" }) === "ready")
check("a failing omarchy-default-agent: unset", agentState({ "omarchy-agent-prompt": "", "omarchy-default-agent": "exit 3" }) === "unset")
check("no omarchy-default-agent to ask: Ask left alone", agentState({ "omarchy-agent-prompt": "" }) === "ready")

// ---- strings ----
const en = JSON.parse(fs.readFileSync(path.join(__dirname, "../shell/omnibar/i18n/en.json"), "utf8"))
const keys = new Set([...qml.matchAll(/strings\.t\("([A-Za-z]+)"\)/g)].map(m => m[1]))
for (const n of ["askNoAgent", "askNoCommand"]) { keys.add(n); keys.add(n + "Fix") }   // built as notice + "Fix"
for (const k of keys) check("en.json has " + k, typeof en[k] === "string" && en[k].length > 0)
check("the unset notice names the fix", /omarchy default agent/.test(en.askNoAgent))

console.log(`omnibar: ${checks - failures}/${checks} passed`)
process.exit(failures ? 1 : 0)
