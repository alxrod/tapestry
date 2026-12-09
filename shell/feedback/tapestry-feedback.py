#!/usr/bin/env python3
"""Tapestry's feedback reporter: the one process that reads logs and talks to the network.

The popup (Panel.qml) and the retry service (Service.qml) run this with the standard library's
Python, never touching a file or a socket themselves. Commands, each printing one JSON object:

  prepare        Collect Tapestry's own logs, redact them, and write them to a draft file in the
                 outbox. Prints each source (the path or command it came from, lines, bytes,
                 redactions, whether it is present here) and the draft's id and path.
  send           Read a report, one JSON line on stdin ({"type", "title", "description", "logs",
                 "draft"}), save it in the outbox, then try to send it. Prints what happened.
  flush          Try every saved report whose wait is over. Prints what was sent and what is
                 still waiting or was rejected.
  discard ID     Delete a saved report (or a draft's logs).

A report is saved before the first attempt, so a crash, a reboot or no network loses nothing:
outbox/<id>.json holds the request and outbox/<id>.txt the redacted logs, byte for byte the
`logs` string the request carries. A report that is sent is deleted; one the server rejects
stays until it is discarded. Nothing leaves the computer while no endpoint is set.

The server is LogCollector's `POST /v1/bugs` (JSON only); see "Feedback" in docs/reference.md.
"""

import datetime
import email.utils
import fcntl
import http.client
import json
import os
import platform
import re
import subprocess
import sys
import time
import urllib.error
import urllib.parse
import urllib.request
import uuid

# Where reports go: LogCollector's bug route on Tapestry's feedback host (https only). Empty would
# mean Send only saves to the outbox and nothing leaves this computer.
ENDPOINT = "https://feedback.alexbrodriguez.net/v1/bugs"
# For tests and local servers, in place of ENDPOINT: https anywhere, or plain http to this computer
# only. An override that is neither sends nothing; it never falls back to ENDPOINT.
ENDPOINT_ENV = "TAPESTRY_FEEDBACK_URL"
BUNDLE_ID = "io.github.alxrod.tapestry"
APP_NAME = "Tapestry"

TIMEOUT_S = 30
TITLE_MAX = 200
DESCRIPTION_MAX = 10000
LOGS_MAX = 512 * 1024
# A 429 without a usable Retry-After waits this long; no wait is longer than two days.
RETRY_DEFAULT_S = 3600
RETRY_MAX_S = 2 * 86400
# A draft's logs that never became a report (the popup closed, the box unticked) are swept after
# this long. Not sooner: the popup may still be open with them listed.
DRAFT_TTL_S = 6 * 3600
LOOPBACK_HOSTS = {"127.0.0.1", "::1", "localhost"}
# Short names, and ones that are everyday words in these logs, are never redacted as the user name.
GENERIC_USERS = {"user", "root", "admin", "arch", "omarchy", "tapestry", "home", "test", "guest"}
KEY_PATTERNS = [
    r"sk-[A-Za-z0-9_-]{8,}",
    r"ghp_[A-Za-z0-9]{16,}",
    r"github_pat_[A-Za-z0-9_]{16,}",
    r"lin_api_[A-Za-z0-9]{16,}",
    r"xox[a-z]-[A-Za-z0-9-]{8,}",
    r"AKIA[0-9A-Z]{16}",
]
EMAIL = re.compile(r"[A-Za-z0-9._%+-]+@[A-Za-z0-9.-]+\.[A-Za-z]{2,}")
ID_RE = re.compile(r"^[0-9a-f]{32}$")


def home():
    return os.environ.get("HOME") or os.path.expanduser("~")


def state_dir():
    base = os.environ.get("XDG_STATE_HOME") or os.path.join(home(), ".local", "state")
    return os.path.join(base, "tapestry")


def outbox_dir():
    return os.path.join(state_dir(), "feedback", "outbox")


def shown(path):
    """A path as the popup shows it: the home folder as ~."""
    h = home().rstrip("/")
    return "~" + path[len(h):] if h and (path == h or path.startswith(h + "/")) else path


def sources():
    """Tapestry's own logs, newest lines only. (label, kind, what)."""
    s = state_dir()
    files = ["loads.log", "xreal-plug.log", "xreal-wear.log", "disabled-features"]
    out = [(shown(os.path.join(s, f)), "file", os.path.join(s, f)) for f in files]
    journal = ["journalctl", "--user", "-t", "tapestry-xreal", "--no-hostname"]
    out.append((" ".join(journal), "command", journal + ["-n", "5000", "--no-pager", "-q"]))
    out.append(("tapestry status", "command", ["tapestry", "status"]))
    return out


# --- redaction --------------------------------------------------------------------------------

def user_name():
    for key in ("USER", "LOGNAME"):
        if os.environ.get(key):
            return os.environ[key]
    return os.path.basename(home().rstrip("/"))


def redact(text, home_dir=None, user=None):
    """Redact text on this computer, in order: the home folder, any /home/<name>, email
    addresses, the user name, and anything that looks like a key. Returns (text, count)."""
    home_dir = (home() if home_dir is None else home_dir).rstrip("/")
    user = user_name() if user is None else user
    count = 0

    def sub(pattern, repl, s, flags=0):
        nonlocal count
        s, n = re.subn(pattern, repl, s, flags=flags)
        count += n
        return s

    if home_dir and home_dir != "/":
        text = sub(re.escape(home_dir) + r"(?![A-Za-z0-9._-])", "~", text)
    text = sub(r"/home/[^/\s:'\"]+", "/home/[user]", text)
    # Whole addresses before the user name: a name redacted first would leave the domain.
    text = sub(EMAIL, "[email]", text)
    if user and len(user) >= 3 and user.lower() not in GENERIC_USERS:
        text = sub(r"(?<![A-Za-z0-9])" + re.escape(user) + r"(?![A-Za-z0-9])", "[user]", text,
                   re.IGNORECASE)
    for pattern in KEY_PATTERNS:
        text = sub(pattern, "[key]", text)
    return text, count


# --- collecting -------------------------------------------------------------------------------

def read_source(kind, what):
    """The source's text, or None when it isn't on this computer (or can't be read)."""
    if kind == "file":
        try:
            with open(what, "rb") as f:
                f.seek(0, os.SEEK_END)
                size = f.tell()
                # Only the end is ever used; a little extra so whole lines survive the cut.
                f.seek(max(0, size - 2 * LOGS_MAX))
                return f.read().decode("utf-8", "replace")
        except OSError:
            return None
    try:
        r = subprocess.run(what, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, timeout=10,
                           check=False)
    except (OSError, subprocess.SubprocessError):
        return None
    return r.stdout.decode("utf-8", "replace")


def tail(text, budget):
    """The newest whole lines of text that fit in budget bytes."""
    lines = text.splitlines(keepends=True)
    kept, size = [], 0
    for line in reversed(lines):
        n = len(line.encode("utf-8"))
        if size + n > budget:
            break
        kept.append(line)
        size += n
    kept.reverse()
    return "".join(kept)


def collect():
    """(entries for the popup, the logs string the request carries)."""
    srcs = sources()
    raw = [(label, kind, read_source(kind, what)) for label, kind, what in srcs]
    # An empty file or a command with nothing to say is left out like a missing one.
    raw = [(label, kind, text if text and text.strip() else None) for label, kind, text in raw]
    present = [r for r in raw if r[2] is not None]
    entries, parts = [], []
    remaining = LOGS_MAX
    left = len(present)
    for label, kind, text in raw:
        if text is None:
            entries.append({"shown_path": label, "kind": kind, "present": False,
                            "lines": 0, "bytes": 0, "redactions": 0})
            continue
        share = remaining // max(1, left)
        left -= 1
        clean, _ = redact(text)
        # Room for the header line, so the whole part stays within its share.
        body = tail(clean, max(0, share - 200))
        if body and not body.endswith("\n"):
            body += "\n"
        lines = body.count("\n")
        # Redactions counted in the lines sent, not in the ones left out.
        sent_redactions = count_redactions_in_sent(text, lines)
        header = "== %s (last %d lines, %d redactions) ==\n" % (label, lines, sent_redactions)
        part = header + body
        size = len(part.encode("utf-8"))
        remaining -= size
        parts.append(part)
        entries.append({"shown_path": label, "kind": kind, "present": True, "lines": lines,
                        "bytes": len(body.encode("utf-8")), "redactions": sent_redactions})
    return entries, "".join(parts)


def count_redactions_in_sent(raw, want):
    """How many redactions fall in the lines that are sent: the same number of newest raw lines
    (every redaction stays within its line, so the lines match one for one)."""
    lines = raw.splitlines(keepends=True)
    return redact("".join(lines[-want:]) if want else "")[1]


# --- versions ---------------------------------------------------------------------------------

def run_text(cmd):
    try:
        r = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, timeout=5,
                           check=False)
    except (OSError, subprocess.SubprocessError):
        return ""
    return r.stdout.decode("utf-8", "replace").strip() if r.returncode == 0 else ""


def app_version():
    out = run_text(["pacman", "-Q", "omarchy-tapestry"]).split()
    return out[1] if len(out) == 2 else "unknown"


def os_version():
    parts = []
    omarchy = run_text(["omarchy-version"]).split()
    if omarchy:
        parts.append("Omarchy " + omarchy[-1])
    hypr = run_text(["hyprctl", "version", "-j"])
    try:
        info = json.loads(hypr) if hypr else {}
        v = str(info.get("version") or info.get("tag") or "").lstrip("v")
    except (ValueError, AttributeError):
        v = ""
    if v:
        parts.append("Hyprland " + v)
    parts.append("Linux %s (%s)" % (platform.release(), platform.machine()))
    return " · ".join(parts)


# --- endpoint and sending ---------------------------------------------------------------------

def endpoint():
    """The URL to send to, or "" when none is set (or the override isn't allowed)."""
    override = os.environ.get(ENDPOINT_ENV, "")
    url = override or ENDPOINT
    if not url:
        return ""
    u = urllib.parse.urlsplit(url)
    if u.scheme == "https" and u.hostname:
        return url
    if u.scheme == "http" and (u.hostname or "") in LOOPBACK_HOSTS:
        return url
    if override:
        print("tapestry-feedback: %s must be https, or http to this computer (127.0.0.1, ::1 or "
              "localhost); ignored" % ENDPOINT_ENV, file=sys.stderr)
    return ""


def retry_after(value, now):
    """Seconds to wait from a Retry-After header: seconds, or an HTTP date."""
    if value:
        value = value.strip()
        if value.isdigit():
            return min(RETRY_MAX_S, max(1, int(value)))
        try:
            when = email.utils.parsedate_to_datetime(value)
            if when.tzinfo is None:
                when = when.replace(tzinfo=datetime.timezone.utc)
            return min(RETRY_MAX_S, max(1, int(when.timestamp() - now)))
        except (TypeError, ValueError, IndexError, OverflowError):
            pass
    return RETRY_DEFAULT_S


def error_of(body):
    try:
        e = json.loads(body).get("error")
        return str(e) if e else ""
    except (ValueError, AttributeError):
        return ""


def classify(status, body, headers, now):
    """What an answer means for the report: (state, fields). States: filed, received (sent),
    rejected (kept until discarded), queued (tried again later)."""
    if 200 <= status < 300:
        try:
            data = json.loads(body)
        except ValueError:
            data = {}
        if not isinstance(data, dict):
            data = {}
        rid = str(data.get("id") or "")
        if data.get("destination") == "linear" and rid:
            return "filed", {"issue": rid, "url": str(data.get("url") or "")}
        return "received", {"issue": rid}
    if status == 429:
        wait = retry_after(headers.get("Retry-After"), now)
        return "queued", {"error": error_of(body) or "rate_limited", "not_before": now + wait}
    if status == 408 or status >= 500:
        return "queued", {"error": "http_%d" % status, "not_before": 0}
    if status == 413:
        return "rejected", {"error": "too_large", "detail": "the report is too large"}
    return "rejected", {"error": "http_%d" % status, "detail": error_of(body) or "HTTP %d" % status}


def post(url, body):
    """(status, body text, headers) or raises OSError for no answer."""
    data = json.dumps(body, ensure_ascii=False).encode("utf-8")
    req = urllib.request.Request(url, data=data, method="POST", headers={
        "Content-Type": "application/json",
        "x-bundle-id": BUNDLE_ID,
        "x-app-name": APP_NAME,
        "User-Agent": "tapestry-feedback/%s" % body.get("app_version", "unknown"),
    })
    try:
        with urllib.request.urlopen(req, timeout=TIMEOUT_S) as r:
            return r.status, r.read().decode("utf-8", "replace"), r.headers
    except urllib.error.HTTPError as e:
        with e:
            try:
                text = e.read().decode("utf-8", "replace")
            except OSError:
                text = ""
            return e.code, text, e.headers or {}


# --- the outbox -------------------------------------------------------------------------------

def write_atomic(path, data):
    tmp = "%s.%d.tmp" % (path, os.getpid())
    with open(tmp, "wb") as f:
        f.write(data)
        f.flush()
        os.fsync(f.fileno())
    os.replace(tmp, path)


def entry_paths(rid):
    d = outbox_dir()
    return os.path.join(d, rid + ".json"), os.path.join(d, rid + ".txt")


def load(rid):
    try:
        with open(entry_paths(rid)[0], encoding="utf-8") as f:
            return json.load(f)
    except (OSError, ValueError):
        return None


def save(entry):
    os.makedirs(outbox_dir(), exist_ok=True)
    write_atomic(entry_paths(entry["id"])[0],
                 json.dumps(entry, ensure_ascii=False, indent=1).encode("utf-8"))


def remove(rid):
    for p in entry_paths(rid):
        try:
            os.unlink(p)
        except FileNotFoundError:
            pass


def ids():
    try:
        names = os.listdir(outbox_dir())
    except OSError:
        return []
    return sorted({n[:-5] for n in names if n.endswith(".json") and ID_RE.match(n[:-5])})


def sweep(now):
    """Delete draft logs that never became a report, once they are old."""
    try:
        names = os.listdir(outbox_dir())
    except OSError:
        return
    for n in names:
        rid = n[:-4]
        if not n.endswith(".txt") or not ID_RE.match(rid):
            continue
        if os.path.exists(entry_paths(rid)[0]):
            continue
        try:
            if now - os.path.getmtime(os.path.join(outbox_dir(), n)) > DRAFT_TTL_S:
                os.unlink(os.path.join(outbox_dir(), n))
        except OSError:
            pass


def summary(entry):
    return {"id": entry["id"], "title": entry["request"].get("title", ""),
            "type": entry["request"].get("metadata", {}).get("issue_classification", "bug"),
            "state": entry.get("state", "waiting"), "error": entry.get("last_error", ""),
            "detail": entry.get("detail", ""), "not_before": entry.get("not_before", 0)}


def attempt(rid, now):
    """Try to send one saved report, unless another process is sending it. Returns the result
    for the popup, or None when it isn't due, is rejected, or is being sent elsewhere."""
    path, txt = entry_paths(rid)
    try:
        fd = os.open(path, os.O_RDWR)
    except OSError:
        return None
    try:
        try:
            fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except OSError:
            return None
        entry = load(rid)
        # Sent and deleted by another process between the listing and the lock.
        if entry is None or not os.path.exists(path):
            return None
        if entry.get("state") == "rejected" or entry.get("not_before", 0) > now:
            return None
        url = endpoint()
        if not url:
            entry.update(last_error="no_endpoint", not_before=0)
            save(entry)
            return dict(summary(entry), state="queued")
        body = dict(entry["request"])
        if entry.get("has_logs"):
            try:
                with open(txt, encoding="utf-8") as f:
                    body["logs"] = f.read()
            except OSError:
                pass
        entry["attempts"] = entry.get("attempts", 0) + 1
        try:
            status, text, headers = post(url, body)
            state, fields = classify(status, text, headers, now)
        except (OSError, ValueError, http.client.HTTPException) as e:
            # No answer: DNS, TLS, refused, reset, timed out. All tried again later.
            state, fields = "queued", {"error": "unreachable", "detail": type(e).__name__,
                                       "not_before": 0}
        if state in ("filed", "received"):
            remove(rid)
            return dict(summary(entry), state=state, **fields)
        entry["state"] = "rejected" if state == "rejected" else "waiting"
        entry["last_error"] = fields.get("error", "")
        entry["detail"] = fields.get("detail", "")
        entry["not_before"] = fields.get("not_before", 0)
        save(entry)
        return dict(summary(entry), state=state)
    finally:
        os.close(fd)


def pending():
    out = []
    for rid in ids():
        e = load(rid)
        if e is not None:
            out.append(summary(e))
    return out


def waiting_count(entries):
    return sum(1 for e in entries if e["state"] != "rejected")


# --- commands ---------------------------------------------------------------------------------

def cmd_prepare():
    entries, logs = collect()
    rid = uuid.uuid4().hex
    os.makedirs(outbox_dir(), exist_ok=True)
    txt = entry_paths(rid)[1]
    write_atomic(txt, logs.encode("utf-8"))
    return {"draft": rid, "path": shown(txt), "bytes": len(logs.encode("utf-8")),
            "sources": entries}


def validate(report):
    kind = report.get("type", "bug")
    if kind not in ("bug", "feature"):
        return "bad_type"
    title = str(report.get("title") or "").strip()
    if not title:
        return "title_required"
    if len(title) > TITLE_MAX:
        return "title_too_long"
    if len(str(report.get("description") or "")) > DESCRIPTION_MAX:
        return "description_too_long"
    return ""


def cmd_send(stdin):
    now = time.time()
    try:
        report = json.loads(stdin or "{}")
        if not isinstance(report, dict):
            raise ValueError
    except ValueError:
        return {"state": "invalid", "error": "bad_input"}
    problem = validate(report)
    if problem:
        return {"state": "invalid", "error": problem}
    draft = str(report.get("draft") or "")
    rid = draft if ID_RE.match(draft) else uuid.uuid4().hex
    has_logs = bool(report.get("logs"))
    txt = entry_paths(rid)[1]
    if has_logs and not os.path.exists(txt):
        # The draft was swept, or Send came before prepare finished: collect again.
        _, logs = collect()
        os.makedirs(outbox_dir(), exist_ok=True)
        write_atomic(txt, logs.encode("utf-8"))
    elif not has_logs and os.path.exists(txt):
        os.unlink(txt)
    entry = {
        "id": rid,
        "created": datetime.datetime.fromtimestamp(now, datetime.timezone.utc)
        .strftime("%Y-%m-%dT%H:%M:%SZ"),
        "request": {
            "title": str(report["title"]).strip(),
            "description": str(report.get("description") or ""),
            "app_version": app_version(),
            "os_version": os_version(),
            "occurred_at": datetime.datetime.fromtimestamp(now, datetime.timezone.utc)
            .strftime("%Y-%m-%dT%H:%M:%SZ"),
            "metadata": {"issue_classification": report.get("type", "bug")},
        },
        "has_logs": has_logs,
        "state": "waiting",
        "not_before": 0,
        "last_error": "",
        "attempts": 0,
    }
    save(entry)
    result = attempt(rid, now) or dict(summary(entry), state="queued")
    rest = pending()
    result["waiting"] = waiting_count(rest)
    result["entries"] = rest
    return result


def cmd_flush():
    now = time.time()
    sweep(now)
    sent = []
    for rid in ids():
        r = attempt(rid, now)
        if r and r["state"] in ("filed", "received"):
            sent.append(r)
    rest = pending()
    return {"sent": sent, "entries": rest, "waiting": waiting_count(rest),
            "endpoint": bool(endpoint())}


def cmd_discard(rid):
    if not ID_RE.match(rid or ""):
        return {"error": "bad_id"}
    remove(rid)
    sweep(time.time())
    rest = pending()
    return {"discarded": rid, "entries": rest, "waiting": waiting_count(rest)}


def main(argv):
    cmd = argv[1] if len(argv) > 1 else ""
    if cmd == "prepare":
        out = cmd_prepare()
    elif cmd == "send":
        out = cmd_send(sys.stdin.readline())
    elif cmd == "flush":
        out = cmd_flush()
    elif cmd == "discard" and len(argv) == 3:
        out = cmd_discard(argv[2])
    else:
        print("usage: tapestry-feedback.py prepare | send | flush | discard ID", file=sys.stderr)
        return 2
    print(json.dumps(out, ensure_ascii=False))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
