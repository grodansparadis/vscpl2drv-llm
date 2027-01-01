#!/usr/bin/env python3
#
# Talk to vscpl2drv-llm from a terminal.
#
#   vscp-ask.py "How warm is it in the garage?"     one question
#   vscp-ask.py                                      a conversation (empty line or Ctrl-D ends it)
#   vscp-ask.py --state                              what the driver knows now
#   vscp-ask.py --rules                              the rules
#   vscp-ask.py --enable r3 / --disable r3 / --delete r3
#   vscp-ask.py --report                             make a report now
#
# Commands that wait for a confirmation are asked about here: answer y to
# send them.
#
# The address and the token come from --url and --token, or from the
# environment: VSCP_LLM_URL (default http://127.0.0.1:8095) and
# VSCP_LLM_TOKEN, or VSCP_LLM_TOKEN_FILE (a file with the token).
#
# Needs only Python 3 (no packages).
#
# The MIT License (MIT) - Copyright © 2000-2027 Ake Hedman, the VSCP project

import argparse
import json
import os
import sys
import urllib.error
import urllib.request
import uuid


class Api:
    def __init__(self, url, token):
        self.url = url.rstrip("/")
        self.token = token

    def call(self, method, path, body=None, timeout=600):
        req = urllib.request.Request(self.url + path, method=method)
        req.add_header("Content-Type", "application/json")
        if self.token:
            req.add_header("Authorization", "Bearer " + self.token)
        data = json.dumps(body).encode() if body is not None else None
        try:
            with urllib.request.urlopen(req, data=data, timeout=timeout) as r:
                return json.loads(r.read() or b"{}")
        except urllib.error.HTTPError as e:
            try:
                answer = json.loads(e.read() or b"{}")
            except ValueError:
                answer = {}
            if "error" in answer:
                raise SystemExit("Error %d: %s" % (e.code, answer["error"]))
            return answer  # A rule that was not made (422) still has a reply
        except urllib.error.URLError as e:
            raise SystemExit("The driver at %s does not answer: %s" % (self.url, e.reason))


def show_answer(api, a):
    print(a.get("reply", ""))
    for d in a.get("done", []):
        print("  done: " + d)
    for e in a.get("errors", []):
        print("  not done: " + e)
    rule = a.get("rule")
    if rule:
        state = "enabled" if rule.get("enabled") else "disabled (--enable %s to run it)" % rule["id"]
        print("  rule %s: %s [%s]" % (rule["id"], rule.get("description", ""), state))
    for p in a.get("pending", []):
        try:
            yes = input("  send '%s'? [y/N] " % p["text"]).strip().lower() in ("y", "yes")
        except EOFError:
            yes = False
        if yes:
            c = api.call("POST", "/api/confirm/" + p["id"])
            for d in c.get("done", []):
                print("  done: " + d)
            for e in c.get("errors", []):
                print("  not done: " + e)
        else:
            api.call("POST", "/api/cancel/" + p["id"])
            print("  cancelled")


def show_state(api):
    for s in api.call("GET", "/api/state"):
        name = s.get("name", "")
        text = s.get("text") or s.get("state") or "no event yet"
        print("%-40s %s" % (name, text))


def show_rules(api):
    rules = api.call("GET", "/api/rules")
    if not rules:
        print("No rules.")
    for r in rules:
        print("%-4s %-3s %s  (fired %d times)" % (r["id"], "on" if r.get("enabled") else "off",
                                                  r.get("description", ""), r.get("fired", 0)))


def main():
    ap = argparse.ArgumentParser(description="Talk to vscpl2drv-llm")
    ap.add_argument("text", nargs="*", help="a question or command; none: a conversation")
    ap.add_argument("--url", default=os.environ.get("VSCP_LLM_URL", "http://127.0.0.1:8095"))
    ap.add_argument("--token", default=os.environ.get("VSCP_LLM_TOKEN", ""))
    ap.add_argument("--state", action="store_true", help="what the driver knows now")
    ap.add_argument("--rules", action="store_true", help="list the rules")
    ap.add_argument("--enable", metavar="ID")
    ap.add_argument("--disable", metavar="ID")
    ap.add_argument("--delete", metavar="ID")
    ap.add_argument("--report", action="store_true", help="make a report now")
    a = ap.parse_args()
    token = a.token
    if not token and os.environ.get("VSCP_LLM_TOKEN_FILE"):
        with open(os.environ["VSCP_LLM_TOKEN_FILE"], encoding="utf-8") as f:
            token = f.readline().strip()
    api = Api(a.url, token)

    if a.state:
        show_state(api)
    elif a.rules:
        show_rules(api)
    elif a.enable or a.disable:
        r = api.call("POST", "/api/rules/%s/%s" % (a.enable or a.disable, "enable" if a.enable else "disable"))
        print("%s %s: %s" % (r["id"], "on" if r.get("enabled") else "off", r.get("description", "")))
    elif a.delete:
        api.call("DELETE", "/api/rules/" + a.delete)
        print("Deleted " + a.delete)
    elif a.report:
        r = api.call("POST", "/api/reports/run")
        print(r.get("summary", ""))
        for n in r.get("notes", []) + r.get("findings", []):
            print("- " + n)
    elif a.text:
        show_answer(api, api.call("POST", "/api/ask", {"text": " ".join(a.text)}))
    else:
        session = "cli-" + uuid.uuid4().hex[:8]  # The driver keeps the conversation
        while True:
            try:
                line = input("> ").strip()
            except EOFError:
                print()
                break
            if not line:
                break
            print("  ...", end="\r", flush=True)
            show_answer(api, api.call("POST", "/api/ask", {"text": line, "session": session}))
    return 0


if __name__ == "__main__":
    sys.exit(main())
