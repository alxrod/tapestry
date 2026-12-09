"""Tapestry's feedback helper (shell/feedback/tapestry-feedback.py), against the loopback mock of
LogCollector's POST /v1/bugs (tests/feedback_mock.py). Sealed: a scratch HOME and state folder,
fakes for pacman, omarchy-version, hyprctl, journalctl and tapestry first on PATH, and the network
only on 127.0.0.1."""

from pathlib import Path
import fcntl
import json
import os
import runpy
import shutil
import subprocess
import sys
import tempfile
import threading
import time
import unittest
import urllib.parse

ROOT = Path(__file__).resolve().parents[1]
HELPER = ROOT / "shell/feedback/tapestry-feedback.py"
sys.path.insert(0, str(ROOT / "tests"))
import feedback_mock  # noqa: E402

USER = "jordan"

# Lines in the shape each writer prints them, with what must be redacted in them.
CORPUS = {
    # src/load_log.cpp: one line per load and unload.
    "loads.log": [
        "2026-12-07T21:30:00.123 pid 4242 load omarchy-tapestry.so 0.1.4 at 0x7f00a000 "
        "build 9f1c2e from /home/jordan/git/tapestry/build/omarchy-tapestry.so\n",
        "2026-12-07T21:31:00.456 pid 4242 unload 0x7f00a000\n",
    ],
    # src/xreal.cpp xrealTrace: monitor names, sizes, states.
    "xreal-plug.log": [
        "21:30:01.002 settled: scale 1.250\n",
        "21:30:01.100 panel: a frame reached it 33 ms after plug (output eDP-1)\n",
        "21:30:02.000 lid: lid-switch block started (systemd-inhibit, who: tapestry)\n",
    ],
    # libexec/xreal-wear Trace.write.
    "xreal-wear.log": [
        "21:30:03 start: on (the glasses are showing)\n",
        "21:30:04 on  gyro 0.0150 tilt  31.0\n",
        "21:30:05 resync: plugin on, telling it on\n",
    ],
    "disabled-features": [
        "reason=not x86_64\n",
        "features=agent clicks\n",
    ],
}
STATUS = ("installed: yes (0.1.4)\nenabled:   yes\nloaded:    yes (0.1.4)\n"
          "dev mode:  {home}/git/tapestry\ndefault:   tapestry\n")
JOURNAL = ("2026-12-07T21:30:00+0000 tapestry-xreal[99]: xreal-ultrawide: started for DP-3\n"
           "2026-12-07T21:30:01+0000 tapestry-xreal[99]: token ghp_ABCDEFGHIJKLMNOPQRSTUV0123 "
           "for jordan@example.com\n")


def write_fake(bin_dir, name, script):
    p = bin_dir / name
    p.write_text("#!/bin/sh\n" + script)
    p.chmod(0o755)


class Base(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp())
        self.home = self.tmp / "home" / USER
        self.state = self.home / ".local/state"
        (self.state / "tapestry").mkdir(parents=True)
        bin_dir = self.tmp / "bin"
        bin_dir.mkdir()
        write_fake(bin_dir, "pacman", 'echo "omarchy-tapestry 0.1.4"\n')
        write_fake(bin_dir, "omarchy-version", 'echo "4.6.0"\n')
        write_fake(bin_dir, "hyprctl", "echo '{\"version\":\"0.57.1\",\"tag\":\"v0.57.1\"}'\n")
        (self.tmp / "journal.txt").write_text(JOURNAL)
        write_fake(bin_dir, "journalctl", 'cat "%s"\n' % (self.tmp / "journal.txt"))
        (self.tmp / "status.txt").write_text(STATUS.format(home=self.home))
        write_fake(bin_dir, "tapestry", 'cat "%s"\n' % (self.tmp / "status.txt"))
        self.saved_env = dict(os.environ)
        os.environ.clear()
        os.environ.update({"HOME": str(self.home), "USER": USER, "LANG": "C.UTF-8",
                           "PATH": "%s:/usr/bin:/bin" % bin_dir})
        for name, lines in CORPUS.items():
            (self.state / "tapestry" / name).write_text("".join(lines))
        self.mock = feedback_mock.make_server(0, hang_s=3)
        self.thread = threading.Thread(target=self.mock.serve_forever, daemon=True)
        self.thread.start()
        self.url = "http://127.0.0.1:%d/v1/bugs" % self.mock.server_address[1]
        os.environ["TAPESTRY_FEEDBACK_URL"] = self.url
        # The helper's own globals, not run_path's copy of them: a value set here is what its
        # functions read.
        self.h = runpy.run_path(str(HELPER))["endpoint"].__globals__
        self.h["TIMEOUT_S"] = 2
        # Sealed: ENDPOINT is the real host now, so any request off this computer fails the test.
        real_post = self.h["post"]

        def loopback_only(url, body):
            host = urllib.parse.urlsplit(url).hostname
            if host not in ("127.0.0.1", "::1", "localhost"):
                raise AssertionError("a test tried to reach %s" % url)
            return real_post(url, body)
        self.h["post"] = loopback_only

    def tearDown(self):
        self.mock.shutdown()
        self.mock.server_close()
        os.environ.clear()
        os.environ.update(self.saved_env)
        shutil.rmtree(self.tmp)

    @property
    def outbox(self):
        return self.state / "tapestry/feedback/outbox"

    def files(self):
        return sorted(p.name for p in self.outbox.iterdir()) if self.outbox.exists() else []

    def send(self, **report):
        report.setdefault("type", "bug")
        report.setdefault("title", "Map freezes after unplugging glasses")
        report.setdefault("description", "Steps: unplug.")
        return self.h["cmd_send"](json.dumps(report))


class Redaction(Base):
    def test_home_user_email_and_keys(self):
        r = self.h["redact"]
        home = str(self.home)
        text, n = r("dev mode:  %s/git/tapestry\n" % home, home, USER)
        self.assertEqual(text, "dev mode:  ~/git/tapestry\n")
        self.assertEqual(n, 1)
        text, n = r("from /home/sam/x and /home/jordan/y\n", "/nowhere", USER)
        self.assertEqual(text, "from /home/[user]/x and /home/[user]/y\n")
        self.assertEqual(n, 2)
        text, _ = r("Jordan ran it; jordanna didn't\n", "/nowhere", USER)
        self.assertEqual(text, "[user] ran it; jordanna didn't\n")
        text, _ = r("mail a.b+c@mail.example.org now\n", "/nowhere", "zz")
        self.assertEqual(text, "mail [email] now\n")
        keys = ("sk-abcdefgh12345 ghp_ABCDEFGHIJKLMNOPQRSTUV github_pat_ABCDEFGHIJKLMNOPQR_12 "
                "lin_api_ABCDEFGHIJKLMNOPQRST xoxb-1234567890-abc AKIAABCDEFGHIJKLMNOP")
        text, n = r(keys, "/nowhere", "zz")
        self.assertEqual(text, " ".join(["[key]"] * 6))
        self.assertEqual(n, 6)

    def test_short_and_generic_user_names_are_left(self):
        r = self.h["redact"]
        self.assertEqual(r("al was here", "/nowhere", "al")[0], "al was here")
        self.assertEqual(r("omarchy shell", "/nowhere", "omarchy")[0], "omarchy shell")

    def test_writer_corpus_keeps_its_facts(self):
        # Nothing in the writers' own lines is mistaken for private data, apart from the paths.
        r = self.h["redact"]
        for name, lines in CORPUS.items():
            for line in lines:
                text, _ = r(line, str(self.home), USER)
                if "/home/" not in line:
                    self.assertEqual(text, line, name)
                else:
                    self.assertNotIn(USER, text)

    def test_prepare_lists_sources_and_writes_redacted_draft(self):
        out = self.h["cmd_prepare"]()
        by = {s["shown_path"]: s for s in out["sources"]}
        self.assertEqual(list(by), [
            "~/.local/state/tapestry/loads.log", "~/.local/state/tapestry/xreal-plug.log",
            "~/.local/state/tapestry/xreal-wear.log", "~/.local/state/tapestry/disabled-features",
            "journalctl --user -t tapestry-xreal --no-hostname", "tapestry status"])
        self.assertEqual(by["~/.local/state/tapestry/loads.log"]["lines"], 2)
        self.assertEqual(by["~/.local/state/tapestry/loads.log"]["redactions"], 1)
        self.assertEqual(by["journalctl --user -t tapestry-xreal --no-hostname"]["redactions"], 2)
        self.assertEqual(by["tapestry status"]["redactions"], 1)
        self.assertTrue(all(s["present"] for s in out["sources"]))
        self.assertEqual(out["path"], "~/.local/state/tapestry/feedback/outbox/%s.txt" % out["draft"])
        logs = (self.outbox / (out["draft"] + ".txt")).read_text()
        self.assertNotIn(USER, logs)
        self.assertNotIn("example.com", logs)
        self.assertNotIn("ghp_", logs)
        self.assertIn("== ~/.local/state/tapestry/loads.log (last 2 lines, 1 redactions) ==\n", logs)
        self.assertEqual(out["bytes"], len(logs.encode()))

    def test_missing_source_is_not_present_and_not_sent(self):
        (self.state / "tapestry/xreal-wear.log").unlink()
        out = self.h["cmd_prepare"]()
        wear = [s for s in out["sources"] if s["shown_path"].endswith("xreal-wear.log")][0]
        self.assertFalse(wear["present"])
        logs = (self.outbox / (out["draft"] + ".txt")).read_text()
        self.assertNotIn("xreal-wear.log", logs)

    def test_empty_source_is_not_present(self):
        (self.tmp / "journal.txt").write_text("")
        out = self.h["cmd_prepare"]()
        journal = [s for s in out["sources"] if s["shown_path"].startswith("journalctl")][0]
        self.assertFalse(journal["present"])
        self.assertNotIn("== journalctl", (self.outbox / (out["draft"] + ".txt")).read_text())

    def test_logs_capped_newest_lines_kept(self):
        big = "".join("line %07d %s\n" % (i, "x" * 80) for i in range(30000))
        (self.state / "tapestry/loads.log").write_text(big)
        out = self.h["cmd_prepare"]()
        logs = (self.outbox / (out["draft"] + ".txt")).read_text()
        self.assertLessEqual(len(logs.encode()), 512 * 1024)
        self.assertIn("line 0029999", logs)
        self.assertNotIn("line 0000000 ", logs)


class Sending(Base):
    def test_filed_sends_contract_and_deletes(self):
        draft = self.h["cmd_prepare"]()["draft"]
        txt = (self.outbox / (draft + ".txt")).read_text()
        out = self.send(logs=True, draft=draft, type="feature")
        self.assertEqual(out["state"], "filed")
        self.assertEqual(out["issue"], "TAP-1")
        self.assertTrue(out["url"].endswith("/TAP-1"))
        self.assertEqual(out["waiting"], 0)
        self.assertEqual(self.files(), [])
        req = self.mock.requests[0]
        self.assertEqual(req["headers"]["x-bundle-id"], "io.github.alxrod.tapestry")
        self.assertEqual(req["headers"]["x-app-name"], "Tapestry")
        self.assertEqual(req["headers"]["user-agent"], "tapestry-feedback/0.1.4")
        self.assertEqual(req["content_type"], "application/json")
        body = req["body"]
        self.assertEqual(body["logs"], txt)  # the outbox file is exactly what was sent
        self.assertEqual(body["metadata"], {"issue_classification": "feature"})
        self.assertEqual(body["app_version"], "0.1.4")
        self.assertRegex(body["os_version"],
                         r"^Omarchy 4\.6\.0 · Hyprland 0\.57\.1 · Linux \S+ \(\S+\)$")
        self.assertRegex(body["occurred_at"], r"^\d{4}-\d\d-\d\dT\d\d:\d\d:\d\dZ$")
        self.assertEqual(set(body), {"title", "description", "app_version", "os_version",
                                     "occurred_at", "metadata", "logs"})

    def test_without_logs_no_logs_field_and_draft_removed(self):
        draft = self.h["cmd_prepare"]()["draft"]
        out = self.send(logs=False, draft=draft)
        self.assertEqual(out["state"], "filed")
        self.assertNotIn("logs", self.mock.requests[0]["body"])
        self.assertEqual(self.files(), [])

    def test_received_when_stored_by_logcollector(self):
        self.mock.mode = "native"
        out = self.send()
        self.assertEqual((out["state"], out["issue"]), ("received", "a1b2c3d4"))
        self.assertEqual(self.files(), [])

    def test_deduped_answer_is_a_success(self):
        self.mock.mode = "dedupe"
        self.assertEqual(self.send()["issue"], "TAP-1")
        out = self.send()
        self.assertEqual((out["state"], out["issue"]), ("filed", "TAP-1"))
        self.assertEqual(self.files(), [])

    def test_rejections_are_kept_until_discarded(self):
        for mode, error in (("400", "http_400"), ("401", "http_401"), ("413", "too_large")):
            self.mock.mode = mode
            out = self.send(logs=True)
            self.assertEqual(out["state"], "rejected", mode)
            self.assertEqual(out["error"], error)
            self.assertTrue((self.outbox / (out["id"] + ".json")).exists())
            self.assertTrue((self.outbox / (out["id"] + ".txt")).exists())
        self.assertEqual(out["waiting"], 0)
        self.assertEqual(len(out["entries"]), 3)
        self.assertEqual(out["entries"][0]["state"], "rejected")
        before = len(self.mock.requests)
        self.mock.mode = "linear"
        flushed = self.h["cmd_flush"]()
        self.assertEqual(len(self.mock.requests), before)  # never retried
        self.assertEqual(flushed["sent"], [])
        for e in flushed["entries"]:
            self.h["cmd_discard"](e["id"])
        self.assertEqual(self.files(), [])

    def test_400_detail_is_the_servers_reason(self):
        self.mock.mode = "400"
        out = self.send()
        self.assertEqual(out["detail"], "title required")

    def test_server_errors_and_timeouts_are_queued_then_sent(self):
        for mode in ("500", "408", "hang"):
            self.mock.mode = mode
            out = self.send(logs=True)
            self.assertEqual(out["state"], "queued", mode)
            self.assertEqual(out["not_before"], 0)
        self.assertEqual(out["waiting"], 3)
        self.mock.mode = "linear"
        flushed = self.h["cmd_flush"]()
        self.assertEqual(sorted(s["issue"] for s in flushed["sent"]), ["TAP-1", "TAP-2", "TAP-3"])
        self.assertEqual(flushed["waiting"], 0)
        self.assertEqual(self.files(), [])

    def test_unreachable_is_queued(self):
        port = self.mock.server_address[1]
        self.mock.shutdown()
        self.mock.server_close()
        out = self.send(logs=True)
        self.assertEqual((out["state"], out["error"]), ("queued", "unreachable"))
        self.assertEqual(len(self.files()), 2)
        self.mock = feedback_mock.make_server(port)
        threading.Thread(target=self.mock.serve_forever, daemon=True).start()
        self.assertEqual(self.h["cmd_flush"]()["sent"][0]["state"], "filed")

    def test_429_waits_for_retry_after(self):
        self.mock.mode = "429"
        self.mock.retry_after = 600
        now = time.time()
        out = self.send()
        self.assertEqual((out["state"], out["error"]), ("queued", "daily_limit"))
        self.assertAlmostEqual(out["not_before"], now + 600, delta=5)
        self.mock.mode = "linear"
        n = len(self.mock.requests)
        self.assertEqual(self.h["cmd_flush"]()["sent"], [])
        self.assertEqual(len(self.mock.requests), n)  # not before its time
        entry = json.loads((self.outbox / (out["id"] + ".json")).read_text())
        entry["not_before"] = time.time() - 1
        (self.outbox / (out["id"] + ".json")).write_text(json.dumps(entry))
        self.assertEqual(self.h["cmd_flush"]()["sent"][0]["state"], "filed")

    def test_429_global_limit(self):
        self.mock.mode = "429global"
        self.assertEqual(self.send()["error"], "global_limit")

    def test_retry_after_forms(self):
        ra = self.h["retry_after"]
        self.assertEqual(ra("120", 0), 120)
        self.assertEqual(ra("", 0), 3600)
        self.assertEqual(ra("Wed, 21 Oct 2015 07:28:00 GMT", 1445412480 - 60), 60)
        self.assertEqual(ra("99999999", 0), 2 * 86400)
        self.assertEqual(ra("soon", 0), 3600)

    def test_a_locked_report_is_left_to_its_sender(self):
        self.mock.mode = "500"
        out = self.send()
        self.mock.mode = "linear"
        n = len(self.mock.requests)
        fd = os.open(self.outbox / (out["id"] + ".json"), os.O_RDWR)
        try:
            fcntl.flock(fd, fcntl.LOCK_EX)
            self.assertEqual(self.h["cmd_flush"]()["sent"], [])
            self.assertEqual(len(self.mock.requests), n)
        finally:
            os.close(fd)
        self.assertEqual(len(self.h["cmd_flush"]()["sent"]), 1)


class Endpoint(Base):
    def test_default_endpoint_is_the_https_feedback_host(self):
        self.assertEqual(self.h["ENDPOINT"], "https://feedback.alexbrodriguez.net/v1/bugs")
        del os.environ["TAPESTRY_FEEDBACK_URL"]
        self.assertEqual(self.h["endpoint"](), self.h["ENDPOINT"])

    def test_no_endpoint_saves_and_sends_nothing(self):
        # A build with ENDPOINT emptied: Send saves, and nothing leaves the computer.
        del os.environ["TAPESTRY_FEEDBACK_URL"]
        self.h["ENDPOINT"] = ""
        out = self.send(logs=True)
        self.assertEqual((out["state"], out["error"]), ("queued", "no_endpoint"))
        self.assertEqual(self.mock.requests, [])
        self.assertEqual(len(self.files()), 2)
        self.assertFalse(self.h["cmd_flush"]()["endpoint"])

    def test_override_must_be_https_or_loopback_http(self):
        ep = self.h["endpoint"]
        for url, ok in (("https://feedback.example.org/v1/bugs", True),
                        ("http://127.0.0.1:9/v1/bugs", True), ("http://[::1]:9/v1/bugs", True),
                        ("http://localhost:9/v1/bugs", True),
                        ("http://feedback.example.org/v1/bugs", False),
                        ("http://10.0.0.2/v1/bugs", False), ("ftp://x/v1/bugs", False)):
            os.environ["TAPESTRY_FEEDBACK_URL"] = url
            # A refused override sends nothing: it never falls back to the real host.
            self.assertEqual(ep(), url if ok else "", url)


class Validation(Base):
    def test_bad_reports_are_not_saved(self):
        for report, error in (({"title": "  "}, "title_required"),
                              ({"title": "x" * 201}, "title_too_long"),
                              ({"description": "x" * 10001}, "description_too_long"),
                              ({"type": "praise"}, "bad_type")):
            out = self.send(**report)
            self.assertEqual((out["state"], out["error"]), ("invalid", error))
        self.assertEqual(self.files(), [])
        self.assertEqual(self.mock.requests, [])
        self.assertEqual(self.send(title="x" * 200)["state"], "filed")


class Drafts(Base):
    def test_old_orphan_drafts_are_swept_new_ones_kept(self):
        old = self.h["cmd_prepare"]()["draft"]
        new = self.h["cmd_prepare"]()["draft"]
        past = time.time() - 7 * 3600
        os.utime(self.outbox / (old + ".txt"), (past, past))
        self.h["cmd_flush"]()
        self.assertEqual(self.files(), [new + ".txt"])
        self.h["cmd_discard"](new)
        self.assertEqual(self.files(), [])

    def test_send_recollects_a_swept_draft(self):
        out = self.send(logs=True, draft="0" * 32)
        self.assertEqual(out["state"], "filed")
        self.assertIn("== ~/.local/state/tapestry/loads.log", self.mock.requests[0]["body"]["logs"])

    def test_discard_refuses_a_path(self):
        self.assertEqual(self.h["cmd_discard"]("../../x")["error"], "bad_id")


class Cli(Base):
    def run_cli(self, *args, stdin=""):
        r = subprocess.run([sys.executable, "-I", str(HELPER)] + list(args), input=stdin,
                           capture_output=True, text=True, env=os.environ, timeout=30)
        return r.returncode, r.stdout, r.stderr

    def test_send_and_flush_print_json(self):
        rc, out, _ = self.run_cli("send", stdin=json.dumps({"type": "bug", "title": "T"}))
        self.assertEqual(rc, 0)
        self.assertEqual(json.loads(out)["state"], "filed")
        rc, out, _ = self.run_cli("flush")
        self.assertEqual(json.loads(out)["waiting"], 0)

    def test_usage(self):
        self.assertEqual(self.run_cli("bogus")[0], 2)


if __name__ == "__main__":
    unittest.main(verbosity=1)
