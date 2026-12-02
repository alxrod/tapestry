// omnibar-jev: one place that holds the TypeSafe key. Devices send a bearer token (one DEVICE_<id> secret each:
// add = PUT secret, revoke = DELETE secret). The model is pinned here. Never logs bodies, text or headers.
//   POST /health                  -> 204 (prewarm: opens TLS, grows the TCP window)
//   POST /v1/questions?h=HASH      -> 204, remembers the questions (prewarm on omnibar open)
//   GET  /v1/s?h=HASH&t=TEXT       -> Jev answer, or 409 when this isolate doesn't have HASH
//   POST /v1/systemone?h=HASH      -> Jev answer for a full systemOne body (the 409 fallback); remembers its questions
// Keystrokes are tiny GETs because Qt sends request bodies with Nagle on (~25 ms stall per POST).
const enc = new TextEncoder(), known = new Map()   // `${token}:${hash}` -> questions, newest last
function allowed(token, env) {
  const t = enc.encode(token)
  return !!token && Object.entries(env).some(([k, v]) => k.startsWith("DEVICE_") && typeof v === "string" &&
    enc.encode(v).byteLength === t.byteLength && crypto.subtle.timingSafeEqual(enc.encode(v), t))
}
function remember(key, questions) {
  known.delete(key); known.set(key, questions)
  if (known.size > 64) known.delete(known.keys().next().value)
}
function jev(env, text, questions) {
  return fetch("https://api.typesafe.ai/v1/systemone", { method: "POST",
    headers: { Authorization: "Bearer " + env.TYPESAFE_KEY, "Content-Type": "application/json" },
    body: JSON.stringify({ model: env.MODEL, state: { text }, questions }) })
}
export default {
  async fetch(req, env) {
    const url = new URL(req.url), path = url.pathname, h = url.searchParams.get("h") || ""
    if (path === "/health") { await req.arrayBuffer(); return new Response(null, { status: 204 }) }
    const token = (req.headers.get("Authorization") || "").replace(/^Bearer /, "")
    if (!allowed(token, env)) return new Response("unauthorized", { status: 401 })
    if (req.method === "GET" && path === "/v1/s") {
      const questions = known.get(token + ":" + h)
      return questions ? jev(env, url.searchParams.get("t") || "", questions) : new Response("unknown questions", { status: 409 })
    }
    if (req.method === "POST" && path === "/v1/questions") {
      remember(token + ":" + h, await req.json()); return new Response(null, { status: 204 })
    }
    if (req.method === "POST" && path === "/v1/systemone") {
      const body = await req.json()
      if (h) remember(token + ":" + h, body.questions)
      return jev(env, body.state && body.state.text, body.questions)
    }
    return new Response("not found", { status: 404 })
  }
}
