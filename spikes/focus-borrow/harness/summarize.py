#!/usr/bin/env python3
"""Summarizes one measured run (fbrun): lost or misrouted keys, borrow timings, side effects.

usage: summarize.py DIR NAME
"""
import json
import pathlib
import statistics
import sys

PARA = ("The quick brown fox jumps over the lazy dog while the agent works next door.\n"
        "Second line of the user notes, with a caret parked in the middle of a word.\nThird line.")


def lines(path):
    out = []
    for line in pathlib.Path(path).read_text().splitlines():
        line = line.strip()
        if line.startswith("{"):
            try:
                out.append(json.loads(line))
            except ValueError:
                pass
    return out


def pct(values, p):
    if not values:
        return None
    s = sorted(values)
    return round(s[min(len(s) - 1, int(round(p / 100 * (len(s) - 1))))], 1)


def main():
    d, name = pathlib.Path(sys.argv[1]), sys.argv[2]
    typed = (d / f"{name}.typed").read_text()
    bursts = lines(d / f"{name}.bursts.jsonl")
    log = lines(d / f"{name}.log.jsonl")
    dp = json.loads((d / f"{name}.deskpilot.json").read_text())
    tp = json.loads((d / f"{name}.tapestry.json").read_text())
    ipc = (d / f"{name}.ipc.log").read_text().splitlines()
    user_states = [e for e in log if e["src"] == "user" and e["type"] == "state"]
    agent_states = [e for e in log if e["src"] == "agent" and e["type"] == "state"]
    user_final = user_states[-1]["value"] if user_states else None
    agent_final = agent_states[-1]["value"] if agent_states else ""
    case = user_states[-1]["case"] if user_states else "?"
    caret = PARA.index("quick") + 2
    expect_user = PARA[:caret] + typed + PARA[caret:] if case in ("textarea", "contenteditable") else None
    ok_bursts = [b for b in bursts if isinstance(b.get("reply"), dict) and b["reply"].get("ok")]
    failed = [b for b in bursts if b not in ok_bursts]
    expect_agent = "".join(b["burst"] for b in ok_bursts)
    stats = user_states[-1]["stats"] if user_states else {}
    # A user key in the agent's page, or an agent key in the user's, is misrouted.
    user_chars_in_agent = sum(1 for ch in agent_final if ch == "u" or ch == "-") - expect_agent.count("u") - expect_agent.count("-")
    summary = {
        "run": name, "case": case,
        "user_typed_chars": len(typed),
        "user_text_exact": user_final == expect_user if expect_user is not None else None,
        "user_len_delta": (len(user_final) - len(expect_user)) if expect_user is not None and user_final is not None else None,
        "agent_bursts": len(bursts), "agent_bursts_ok": len(ok_bursts),
        "agent_failures": [b.get("reply") for b in failed][:5],
        "agent_text_exact": agent_final == expect_agent,
        "agent_len_delta": len(agent_final) - len(expect_agent),
        "borrows": dp["borrows"], "preempts": dp["preempts"], "refusals": dp["refusals"],
        "borrow_ms": {"n": len(dp["borrow_ms"]), "p50": pct(dp["borrow_ms"], 50), "p90": pct(dp["borrow_ms"], 90),
                      "max": pct(dp["borrow_ms"], 100), "mean": round(statistics.mean(dp["borrow_ms"]), 1) if dp["borrow_ms"] else None},
        "keys_per_borrow": {"p50": pct(dp["keys_per_borrow"], 50), "max": pct(dp["keys_per_borrow"], 100)},
        "wait_ms": {"p50": pct(dp["wait_ms"], 50), "p90": pct(dp["wait_ms"], 90), "max": pct(dp["wait_ms"], 100)},
        "snapshot_ms": {"p50": pct(tp["snapshot_ms"], 50), "max": pct(tp["snapshot_ms"], 100)},
        "frozen_ms": {"p50": pct(tp["frozen_ms"], 50), "max": pct(tp["frozen_ms"], 100)},
        "thaw_after_refocus_ms": {"p50": pct(tp["thaw_after_refocus_ms"], 50), "max": pct(tp["thaw_after_refocus_ms"], 100)},
        "thaws_by_commit": tp["thaws_by_commit"], "thaws_by_cap": tp["thaws_by_cap"],
        "ipc_activewindow_events": sum(1 for l in ipc if l.startswith("activewindow")),
        "ipc_events": len(ipc),
        "user_page": {k: stats.get(k) for k in ("blur", "focus", "winblur", "autosave", "validate", "typingStoppedByBlur",
                                                  "hoverLeave", "hoverEnter", "selChecks", "selMismatch", "keydown", "input")},
        "user_hovered_at_end": stats.get("hovered"),
        "user_has_focus_at_end": user_states[-1].get("hasFocus") if user_states else None,
    }
    if expect_user is not None and user_final is not None and user_final != expect_user:
        import difflib
        summary["user_diff"] = [x for x in difflib.ndiff([expect_user], [user_final]) if x[0] in "+-?"][:6]
    if agent_final != expect_agent:
        summary["agent_expected_tail"] = expect_agent[-80:]
        summary["agent_actual_tail"] = agent_final[-80:]
    print(json.dumps(summary, indent=1))


if __name__ == "__main__":
    main()
