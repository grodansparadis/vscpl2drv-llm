#!/usr/bin/env python3
#
# How well does a model work with vscpl2drv-llm? Sends requests to the
# driver's API and checks what the driver did: the actions it sent, the rule
# it made, or that it only answered. The rules it makes are deleted again.
#
#   python3 eval.py [--url http://127.0.0.1:8095] [--token TOKEN] [--cases cases.json] [--repeat N]
#
# The cases in eval-cases.json fit examples/home/vscpl2drv-llm.json; write
# your own for your configuration. A case:
#
#   {"text": "Turn on the hall light", "actions": ["hall light on"]}
#   {"text": "...", "pending": ["garage heater on"]}            waits for a confirmation
#   {"text": "...", "rule": {"source": "front door", "state": "open",
#                            "after": "22:00", "then": ["hall light on"]}}
#   {"text": "...", "answer": true}                              no action, no rule
#
# Rule checks: source, state, above, below (true: any number), at, after,
# before, days (as the driver lists them: ["mon", ...]), then.
#
# Needs only Python 3 (no packages).
#
# The MIT License (MIT) - Copyright © 2000-2026 Ake Hedman, the VSCP project

import argparse
import json
import os
import sys
import time
import urllib.error
import urllib.request


def call(base, token, method, path, body=None, timeout=600):
    req = urllib.request.Request(base + path, method=method)
    req.add_header("Content-Type", "application/json")
    if token:
        req.add_header("Authorization", "Bearer " + token)
    data = json.dumps(body).encode() if body is not None else None
    try:
        with urllib.request.urlopen(req, data=data, timeout=timeout) as r:
            return r.status, json.loads(r.read() or b"{}")
    except urllib.error.HTTPError as e:
        try:
            return e.code, json.loads(e.read() or b"{}")
        except ValueError:
            return e.code, {}


def names(items):
    out = []
    for i in items:
        out.append(i.split(" (")[0] if isinstance(i, str) else i.get("name", ""))
    return sorted(out)


def check_rule(want, rule):
    problems = []
    if not rule:
        return ["no rule was made"]
    when = rule.get("when", {})
    for key in ("source", "state"):
        if key in want and str(when.get(key, "")).lower() != str(want[key]).lower():
            problems.append("%s is %r, not %r" % (key, when.get(key), want[key]))
    for key in ("above", "below"):
        if key in want:
            if key not in when:
                problems.append("no %r" % key)
            elif want[key] is not True and float(when[key]) != float(want[key]):
                problems.append("%s is %s, not %s" % (key, when[key], want[key]))
    for key in ("at", "after", "before"):
        if key in want and rule.get(key) != want[key]:
            problems.append("%s is %r, not %r" % (key, rule.get(key), want[key]))
    if "days" in want and sorted(rule.get("days", [])) != sorted(want["days"]):
        problems.append("days are %r, not %r" % (rule.get("days"), want["days"]))
    if "then" in want and names(rule.get("then", [])) != sorted(want["then"]):
        problems.append("then is %r, not %r" % (names(rule.get("then", [])), want["then"]))
    return problems


def run_case(base, token, case):
    status, r = call(base, token, "POST", "/api/ask", {"text": case["text"]})
    if status != 200:
        return False, ["HTTP %d: %s" % (status, r.get("error", ""))], 0
    problems = []
    done = names(r.get("done", []))
    pending = names([p["text"] for p in r.get("pending", [])])
    rule = r.get("rule")
    if "actions" in case and done != sorted(case["actions"]):
        problems.append("did %r, not %r" % (done, case["actions"]))
    if "actions" not in case and done:
        problems.append("did %r, should do nothing now" % done)
    if "pending" in case and pending != sorted(case["pending"]):
        problems.append("waits for %r, not %r" % (pending, case["pending"]))
    if "rule" in case:
        problems += check_rule(case["rule"], rule)
    elif rule:
        problems.append("made a rule it should not: " + rule.get("description", ""))
    if rule and rule.get("id"):
        call(base, token, "DELETE", "/api/rules/" + rule["id"])
    for p in r.get("pending", []):
        call(base, token, "POST", "/api/cancel/" + p["id"])
    if problems and r.get("errors"):
        problems.append("driver: " + "; ".join(r["errors"]))
    return not problems, problems, r.get("seconds", 0)


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    ap = argparse.ArgumentParser()
    ap.add_argument("--url", default="http://127.0.0.1:8095")
    ap.add_argument("--token", default="")
    ap.add_argument("--cases", default=os.path.join(here, "eval-cases.json"))
    ap.add_argument("--repeat", type=int, default=1)
    a = ap.parse_args()
    with open(a.cases, encoding="utf-8") as f:
        cases = json.load(f)
    status, info = call(a.url, a.token, "GET", "/api/status")
    if status != 200:
        sys.exit("The driver's API at %s does not answer (HTTP %d)" % (a.url, status))
    print("Model %s (%s), %d cases x %d" % (info.get("model"), info.get("api"), len(cases), a.repeat))
    passed = total = 0
    seconds = []
    for n in range(a.repeat):
        for case in cases:
            ok, problems, s = run_case(a.url, a.token, case)
            total += 1
            passed += ok
            seconds.append(s)
            print("%s %5.1f s  %s%s" % ("PASS" if ok else "FAIL", s, case["text"],
                                        "" if ok else "\n            " + "\n            ".join(problems)), flush=True)
    seconds.sort()
    print("%d of %d passed (%.0f %%), median %.1f s per answer" %
          (passed, total, 100.0 * passed / max(total, 1), seconds[len(seconds) // 2] if seconds else 0))
    return 0 if passed == total else 1


if __name__ == "__main__":
    sys.exit(main())
