#!/usr/bin/env python3
"""Test pages for the focus-borrowing spike, served on 127.0.0.1:8000 in the VM.

/user   the user's page: a textarea, a contenteditable, a code-editor-like block and a <select>,
        with counters for every focus, blur, hover and side effect a borrow could cause.
/agent  the agent's page: one autofocused textarea that receives the agent's keys.
/log    POST appends a JSON event (one per line) to log.jsonl; GET returns them; DELETE clears.
"""
import http.server
import json
import pathlib
import sys
import threading

HERE = pathlib.Path(__file__).resolve().parent
LOG = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else "/tmp/fb-log.jsonl")
LOCK = threading.Lock()


class Handler(http.server.BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def send(self, code, body, kind="text/plain"):
        data = body.encode() if isinstance(body, str) else body
        self.send_response(code)
        self.send_header("Content-Type", kind)
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        path = self.path.split("?")[0]
        if path in ("/user", "/agent"):
            return self.send(200, (HERE / f"{path[1:]}.html").read_text(), "text/html")
        if path == "/log":
            with LOCK:
                body = LOG.read_text() if LOG.exists() else ""
            return self.send(200, body, "application/x-ndjson")
        self.send(404, "not found")

    def do_POST(self):
        if self.path.split("?")[0] != "/log":
            return self.send(404, "not found")
        raw = self.rfile.read(int(self.headers.get("Content-Length", 0)))
        try:
            events = json.loads(raw)
        except ValueError:
            return self.send(400, "bad json")
        if isinstance(events, dict):
            events = [events]
        with LOCK, LOG.open("a") as f:
            for e in events:
                f.write(json.dumps(e) + "\n")
        self.send(204, "")

    def do_DELETE(self):
        with LOCK:
            LOG.write_text("")
        self.send(204, "")


if __name__ == "__main__":
    http.server.ThreadingHTTPServer(("127.0.0.1", 8000), Handler).serve_forever()
