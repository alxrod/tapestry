#!/usr/bin/env python3
"""A fake ntfy server and phone, for testing passkey-push pair offline.

  fake-ntfy.py PORT STATE_DIR [KEEPALIVE_SECONDS]

Serves the three ntfy calls pairing uses:
  GET  /<topic>/json             subscribe: an "open" event, then one "message" event per publish
  POST /<topic>                  publish, with the Click/Title headers as ntfy takes them
  GET  /<topic>/trigger?message= publish by GET, the way a tapped link does

and plays the phone: when STATE_DIR/phone says "tap", a publish that carries a
Click header is "tapped" by fetching its Click URL. Any other content (or no
file) leaves it untapped. Subscribers get a keepalive line every KEEPALIVE_SECONDS
(default 1), as ntfy sends one every 45. Each publish is appended to STATE_DIR/published as
one JSON line, so tests can check what was sent.
"""
import json
import os
import sys
import threading
import time
import urllib.parse
import urllib.request
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

PORT = int(sys.argv[1])
STATE = sys.argv[2]
KEEPALIVE = float(sys.argv[3]) if len(sys.argv) > 3 else 1.0
subscribers = {}  # topic -> list of (condition, queue)
lock = threading.Lock()


def phone_taps():
    try:
        with open(os.path.join(STATE, "phone")) as f:
            return f.read().strip() == "tap"
    except FileNotFoundError:
        return False


def publish(topic, message, click=None, title=None):
    with lock:
        with open(os.path.join(STATE, "published"), "a") as f:
            f.write(json.dumps({"topic": topic, "message": message, "click": click, "title": title}) + "\n")
        event = {"id": str(time.time_ns()), "time": int(time.time()), "event": "message",
                 "topic": topic, "message": message}
        for cond, queue in subscribers.get(topic, []):
            with cond:
                queue.append(event)
                cond.notify()
    if click and phone_taps():
        # The phone fetches the tap target a moment later, like a person would.
        def tap():
            time.sleep(0.3)
            try:
                urllib.request.urlopen(click, timeout=5).read()
            except Exception as e:  # noqa: BLE001 - a fake phone just logs it
                print("fake phone: tap failed:", e, file=sys.stderr)
        threading.Thread(target=tap, daemon=True).start()


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.0"

    def log_message(self, *args):
        pass

    def reply(self, code, body=b"{}"):
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        url = urllib.parse.urlsplit(self.path)
        parts = url.path.strip("/").split("/")
        if len(parts) == 2 and parts[1] == "json":
            self.subscribe(parts[0])
        elif len(parts) == 2 and parts[1] == "trigger":
            message = urllib.parse.parse_qs(url.query).get("message", ["triggered"])[0]
            publish(parts[0], message)
            self.reply(200)
        else:
            self.reply(404)

    def do_POST(self):
        parts = self.path.strip("/").split("/")
        if len(parts) != 1 or not parts[0]:
            self.reply(404)
            return
        length = int(self.headers.get("Content-Length") or 0)
        body = self.rfile.read(length).decode()
        publish(parts[0], body, self.headers.get("Click"), self.headers.get("Title"))
        self.reply(200)

    def subscribe(self, topic):
        cond, queue = threading.Condition(), []
        with lock:
            subscribers.setdefault(topic, []).append((cond, queue))
        try:
            self.send_response(200)
            self.send_header("Content-Type", "application/x-ndjson")
            self.end_headers()
            self.send_line({"id": "open", "time": int(time.time()), "event": "open", "topic": topic})
            while True:
                with cond:
                    cond.wait_for(lambda: queue, timeout=KEEPALIVE)
                    events, queue[:] = list(queue), []
                for event in events:
                    self.send_line(event)
                if not events:
                    self.send_line({"event": "keepalive", "topic": topic})
        except (BrokenPipeError, ConnectionResetError):
            pass
        finally:
            with lock:
                subscribers[topic].remove((cond, queue))

    def send_line(self, obj):
        self.wfile.write((json.dumps(obj) + "\n").encode())
        self.wfile.flush()


ThreadingHTTPServer.daemon_threads = True
server = ThreadingHTTPServer(("127.0.0.1", PORT), Handler)
open(os.path.join(STATE, "ready"), "w").close()
server.serve_forever()
