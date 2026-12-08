#!/usr/bin/env python3
"""A loopback stand-in for LogCollector's `POST /v1/bugs`, as Tapestry's feedback reporter uses it.

  python3 tests/feedback_mock.py [--port 8765] [--mode linear] [--record FILE]
  TAPESTRY_FEEDBACK_URL=http://127.0.0.1:8765/v1/bugs  # points the helper here

Modes (the answer to every report until changed):
  linear     201, filed in Linear as TAP-<n>
  native     201, stored by LogCollector itself (not in Linear)
  dedupe     201 with the first report's answer again (an identical body sent twice)
  400 401 413 500 408  that status, with LogCollector's error body (--error sets 400's)
  429        daily_limit, with Retry-After (--retry-after, default 120)
  429global  global_limit, with Retry-After
  hang       never answers (the client's timeout)

`POST /mock/mode` with a mode as its body switches it while running (for a live demo);
`GET /mock/requests` lists what was received. Binds 127.0.0.1 only.
Like the real server, a report without x-bundle-id gets 401 and one without a title 400.
"""

import argparse
import json
import sys
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

ERRORS = {
    400: "title required",
    401: "missing app credentials (set x-api-key or x-bundle-id)",
    408: "request timeout",
    500: "submission failed",
}


class Handler(BaseHTTPRequestHandler):
    server_version = "feedback-mock"

    def log_message(self, fmt, *args):
        if not self.server.quiet:
            sys.stderr.write("feedback-mock: " + (fmt % args) + "\n")

    def answer(self, status, body, headers=None):
        data = body if isinstance(body, bytes) else json.dumps(body).encode()
        self.send_response(status)
        self.send_header("Content-Type", "application/json" if not isinstance(body, bytes)
                         else "text/plain")
        self.send_header("Content-Length", str(len(data)))
        for k, v in (headers or {}).items():
            self.send_header(k, v)
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        if self.path == "/mock/requests":
            self.answer(200, self.server.requests)
        else:
            self.answer(404, {"error": "not found"})

    def do_POST(self):
        length = int(self.headers.get("Content-Length") or 0)
        raw = self.rfile.read(length) if length else b""
        if self.path == "/mock/mode":
            self.server.mode = raw.decode().strip()
            self.answer(200, {"mode": self.server.mode})
            return
        if self.path != "/v1/bugs":
            self.answer(404, {"error": "not found"})
            return
        srv = self.server
        record = {"headers": {k.lower(): v for k, v in self.headers.items()},
                  "content_type": self.headers.get("Content-Type", ""), "mode": srv.mode}
        try:
            record["body"] = json.loads(raw.decode("utf-8"))
        except ValueError:
            record["body"] = None
        with srv.lock:
            srv.requests.append(record)
            if srv.record_file:
                with open(srv.record_file, "a", encoding="utf-8") as f:
                    f.write(json.dumps(record) + "\n")
        mode = srv.mode
        if mode == "hang":
            time.sleep(srv.hang_s)
            return
        if not self.headers.get("x-bundle-id"):
            self.answer(401, {"error": ERRORS[401]})
            return
        if not self.headers.get("Content-Type", "").startswith("application/json") or \
                record["body"] is None:
            self.answer(400, {"error": "invalid json"})
            return
        if not str(record["body"].get("title") or "").strip():
            self.answer(400, {"error": "title required"})
            return
        now = time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime())
        if mode in ("linear", "dedupe"):
            if mode == "dedupe" and srv.first_answer:
                self.answer(201, srv.first_answer)
                return
            with srv.lock:
                srv.issue += 1
                n = srv.issue
            out = {"id": "TAP-%d" % n, "created_at": now, "destination": "linear",
                   "url": "https://linear.app/example/issue/TAP-%d" % n}
            srv.first_answer = srv.first_answer or out
            self.answer(201, out)
        elif mode == "native":
            self.answer(201, {"id": "a1b2c3d4", "created_at": now, "app_id": "app",
                              "bundle_id": self.headers.get("x-bundle-id"),
                              "attachments_count": 1 if record["body"].get("logs") else 0})
        elif mode in ("429", "429global"):
            self.answer(429, {"error": "daily_limit" if mode == "429" else "global_limit"},
                        {"Retry-After": str(srv.retry_after)})
        elif mode == "413":
            self.answer(413, b"Payload Too Large")
        elif mode == "400":
            self.answer(400, {"error": srv.error_400})
        elif mode.isdigit() and int(mode) in ERRORS:
            self.answer(int(mode), {"error": ERRORS[int(mode)]})
        else:
            self.answer(500, {"error": "submission failed"})


def make_server(port=0, mode="linear", retry_after=120, record_file=None, quiet=True,
                hang_s=60, error_400=ERRORS[400]):
    srv = ThreadingHTTPServer(("127.0.0.1", port), Handler)
    srv.daemon_threads = True
    srv.mode = mode
    srv.retry_after = retry_after
    srv.record_file = record_file
    srv.quiet = quiet
    srv.hang_s = hang_s
    srv.error_400 = error_400
    srv.requests = []
    srv.issue = 0
    srv.first_answer = None
    srv.lock = threading.Lock()
    return srv


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--port", type=int, default=8765)
    p.add_argument("--mode", default="linear")
    p.add_argument("--retry-after", type=int, default=120)
    p.add_argument("--record")
    p.add_argument("--error", default=ERRORS[400], help="the reason a 400 gives")
    a = p.parse_args()
    srv = make_server(a.port, a.mode, a.retry_after, a.record, quiet=False, error_400=a.error)
    print("feedback-mock: http://127.0.0.1:%d/v1/bugs (%s)" % (srv.server_address[1], a.mode),
          flush=True)
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
