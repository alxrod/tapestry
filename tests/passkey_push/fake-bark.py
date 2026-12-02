#!/usr/bin/env python3
"""A fake Bark server and iPhone, for testing passkey-push offline.

  fake-bark.py PORT STATE_DIR

Serves POST /push with a JSON body, as Bark's server takes it (bark-server's
route_push.go), and reads each push the way the Bark app would:
  - device_key must equal STATE_DIR/device-key. Otherwise it answers 400 with Bark's
    message, which, like the real server's, repeats the key.
  - When STATE_DIR/encryption-key exists, the push must be encrypted: "ciphertext"
    (base64) and a 16-character "iv", AES-CBC with PKCS7 padding, the key and IV being
    the bytes of their characters and AES128/192/256 picked by the key's length, as
    Bark's Encryption Settings and its notification extension do. The JSON inside is
    decrypted (with openssl) and its fields read, keys lowercased as Bark does.
    Without the file, the fields are read from the request itself.
Each push is appended to STATE_DIR/pushes as one JSON line: the fields found, whether it
was encrypted, and "problems", a list that is empty when the push is what passkey-push
should send (time sensitive, grouped, kept out of history, nothing leaked around the
ciphertext). STATE_DIR/status, when it holds a number, makes every push answer with that
HTTP status instead. When STATE_DIR/phone says "tap", the phone "taps" the notification a
moment later by fetching its url, as Bark does for a link.
"""
import base64
import json
import os
import shutil
import subprocess
import sys
import threading
import time
import urllib.request
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

PORT = int(sys.argv[1])
STATE = sys.argv[2]
# Resolved once at startup, so a test's argv-recording wrappers added to PATH later
# never see this server's own decryption.
OPENSSL = shutil.which("openssl") or "/usr/bin/openssl"
lock = threading.Lock()


def read_state(name):
    try:
        with open(os.path.join(STATE, name)) as f:
            return f.read().strip()
    except FileNotFoundError:
        return None


def decrypt(ciphertext, iv, key):
    bits = {16: 128, 24: 192, 32: 256}.get(len(key.encode()))
    if bits is None:
        raise ValueError("encryption key length")
    if len(iv.encode()) != 16:
        raise ValueError("iv must be 16 characters for CBC")
    data = base64.b64decode(ciphertext, validate=True)
    out = subprocess.run(
        [OPENSSL, "enc", "-d", f"-aes-{bits}-cbc", "-K", key.encode().hex(), "-iv", iv.encode().hex()],
        input=data, capture_output=True, check=True)
    return json.loads(out.stdout.decode())


def check(request):
    """Return (status, response, record) for one push."""
    problems = []
    device_key = request.get("device_key")
    if device_key != read_state("device-key"):
        message = f"failed to get device token: failed to get [{device_key}] device token from database"
        return 400, {"code": 400, "message": message}, {"device_key_ok": False, "problems": ["unknown device key"]}
    key = read_state("encryption-key")
    encrypted = "ciphertext" in request
    fields = request
    if key:
        if not encrypted:
            problems.append("not encrypted")
        else:
            leaked = sorted(set(request) - {"device_key", "ciphertext", "iv", "body"})
            if leaked:
                problems.append("outside the ciphertext: " + ",".join(leaked))
            if "FIDO" in json.dumps(request.get("body", "")):
                problems.append("link outside the ciphertext")
            try:
                fields = decrypt(request["ciphertext"], request.get("iv", ""), key)
            except Exception as e:  # noqa: BLE001 - recorded, like Bark's "Decryption Failed"
                problems.append(f"decryption failed: {e}")
                fields = {}
    elif encrypted:
        problems.append("encrypted, but no encryption key is set up")
    fields = {str(k).lower(): v for k, v in fields.items()}
    record = {
        "device_key_ok": True,
        "encrypted": encrypted,
        "iv": request.get("iv"),
        "title": fields.get("title"),
        "body": fields.get("body"),
        "url": fields.get("url"),
        "level": fields.get("level"),
        "group": fields.get("group"),
        "isarchive": fields.get("isarchive"),
    }
    if record["level"] != "timeSensitive":
        problems.append("level is not timeSensitive")
    if record["isarchive"] != "0":
        problems.append("would be archived")
    if not record["group"]:
        problems.append("no group")
    if not record["url"]:
        problems.append("no url")
    record["problems"] = problems
    status = read_state("status")
    if status:
        return int(status), {"code": int(status), "message": "fake failure"}, record
    return 200, {"code": 200, "message": "success", "timestamp": int(time.time())}, record


def tap_later(url):
    def tap():
        time.sleep(0.3)
        try:
            urllib.request.urlopen(url, timeout=5).read()
        except Exception as e:  # noqa: BLE001 - a fake phone just logs it
            print("fake phone: tap failed:", e, file=sys.stderr)
    threading.Thread(target=tap, daemon=True).start()


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.0"

    def log_message(self, *args):
        pass

    def reply(self, code, obj):
        body = json.dumps(obj).encode()
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_POST(self):
        if self.path != "/push":
            self.reply(404, {"code": 404, "message": "not found"})
            return
        length = int(self.headers.get("Content-Length") or 0)
        raw = self.rfile.read(length)
        try:
            request = json.loads(raw)
            assert isinstance(request, dict)
        except Exception:  # noqa: BLE001
            self.reply(400, {"code": 400, "message": "request bind failed"})
            return
        status, response, record = check(request)
        if not (self.headers.get("Content-Type") or "").startswith("application/json"):
            record["problems"].append("Content-Type is not application/json")
        with lock:
            with open(os.path.join(STATE, "pushes"), "a") as f:
                f.write(json.dumps(record) + "\n")
        self.reply(status, response)
        url = record.get("url") or ""
        if status == 200 and read_state("phone") == "tap" and url.startswith("http"):
            tap_later(url)


ThreadingHTTPServer.daemon_threads = True
server = ThreadingHTTPServer(("127.0.0.1", PORT), Handler)
open(os.path.join(STATE, "ready"), "w").close()
server.serve_forever()
