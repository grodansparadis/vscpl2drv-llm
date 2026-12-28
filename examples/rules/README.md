# Example rules

`rules.json` is a rules file for the [home example](../home/): put it where `rules.file` points (`/var/lib/vscp/vscpl2drv-llm/rules.json`) while the driver is stopped, or send the rules one at a time through the API:

```bash
python3 - <<'PY'
import json, urllib.request
for r in json.load(open("rules.json")):
    for k in ("id", "enabled"):
        r.pop(k)
    req = urllib.request.Request("http://127.0.0.1:8095/api/rules", method="POST",
                                 data=json.dumps({"rule": r}).encode(),
                                 headers={"Content-Type": "application/json"})
    print(json.load(urllib.request.urlopen(req))["description"])
PY
```

Rules sent through the API come disabled; enable them in the chat page.

| Rule | What it shows |
| --- | --- |
| r1 | A state, a time window over midnight and a cooldown |
| r2, r3 | A value going below and above: a frost guard with a gap between on and off, so the heater does not go on and off at each reading |
| r4 | Dusk from a light sensor, only in the afternoon (a cloud at noon is not dusk) |
| r5 | A time of day |
| r6 | Days, a test of another source (`only-if`) and an action with a parameter |

The same rules from sentences, in the chat:

- *When the front door opens between 22:00 and 06:00, turn on the hall light*
- *If the garage gets colder than 3 degrees, start the garage heater*
- *When the garage is warmer than 8 degrees, turn off the garage heater*
- *When it gets dark after 15:00, turn on the porch light*
- *Every night at 23:30 turn off the porch light*
- *On weekdays at 16:30, if it is darkish outside, set the living room lights to 60 percent*
