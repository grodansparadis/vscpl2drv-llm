# A greenhouse

`vscpl2drv-llm.json` watches a greenhouse with one climate node (air temperature, air humidity, soil moisture on sensors 0, 1 and 2) and works a node with a roof vent, a fan and a watering pump, all in zone 4.

What this example shows that the home one does not:

- **A parameter scaled to a byte.** *"Open the vent halfway"* → `open the roof vent` with `opening` 50 → data byte 0 = round(50 × 2.55) = 128. The node takes 0..255.
- **An action with fixed data**: `close the roof vent` is the same Change level event with level 0.
- **A pump that waits for a confirmation.** A sentence never waters by itself: the gardener presses *Do it*.
- **Instructions** for the answers and for the reports, as lists of lines.
- **The page on the network** (`0.0.0.0`) with a token, for a phone in the greenhouse. Make the token with `openssl rand -hex 24 | sudo tee /etc/vscp/secrets/llm-token`, and see [Safety](../../docs/safety.md#the-http-api).
- **States with own words**: the fan's INFORMATION ON and OFF are `running` and `stopped`.
- **A normal range with only one end**: the air humidity has only a `max`, the soil only a `min`.
- **An alarm event with a zone**: an unusual report sends CLASS1.ALARM with zone 4.

Things to say:

- *Are the plants fine?*
- *Open the vent to 30 percent and start the fan*
- *Water the tomatoes* (waits for *Do it*)
- *When it gets warmer than 28 degrees, open the vent fully*
- *When the greenhouse goes below 25 degrees, close the roof vent*
- *Every evening at 21:00 turn off the fan*

Try it with made-up events. The token file may only be readable by the daemon, so give the try tool a token of its own (or `""` for none):

```bash
vscpl2drv-llm-try examples/greenhouse/vscpl2drv-llm.json --listen http://127.0.0.1:8095 --token ""
```
