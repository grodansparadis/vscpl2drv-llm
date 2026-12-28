# A house, with Ollama

`vscpl2drv-llm.json` is a one-family house with a garage:

| Sources | Events |
| --- | --- |
| living room temperature, bathroom humidity | Measurements of node `...:01`, sensor 0 and 1 |
| garage temperature | Measurements of node `...:02` |
| outdoor temperature, outdoor light | The weather station `...:03` |
| front door | INFORMATION OPENED and CLOSED of node `...:10`, as the states `open` and `closed` |

| Actions | Event |
| --- | --- |
| hall light on / off | CONTROL TurnOn / TurnOff, zone 1, subzone 1 |
| porch light on / off | zone 1, subzone 2 |
| living room lights | CONTROL Change level, zone 1, subzone 3, the level 0..100 in byte 0 |
| garage heater on (waits for a confirmation) / off | zone 2, subzone 1 |

Reports come at 07:00 and 19:00, and send an alarm event when something is unusual.

## The model

Install [Ollama](https://ollama.com) and get a model:

```bash
curl -fsSL https://ollama.com/install.sh | sh
ollama pull qwen2.5:3b
```

`keep-alive` `"30m"` keeps the model loaded for 30 minutes after a question: the first question after a pause waits for it to load (a few seconds), the next ones do not.

## Try it without a daemon

`vscpl2drv-llm-try` loads the driver with this configuration, makes up events for each source (temperatures that drift, a door that opens and closes), and prints the events the driver sends:

```bash
vscpl2drv-llm-try examples/home/vscpl2drv-llm.json --every 2
```

```text
[vscpl2drv-llm] [info] Started: model qwen2.5:3b at http://127.0.0.1:11434 (ollama), 6 sources, 7 actions, 0 rules (0 enabled), API at http://127.0.0.1:8095, reports on
```

Open <http://127.0.0.1:8095> and ask *"How warm is it in the garage?"*, or *"Turn on the hall light"*; the try tool prints

```text
=> event to the daemon: VSCP_CLASS1_CONTROL:VSCP_TYPE_CONTROL_TURNON data 0,1,1
```

Options:

| Option | What |
| --- | --- |
| `--url URL`, `--api ollama\|openai`, `--model NAME`, `--json-mode MODE` | The model server, instead of the configuration's |
| `--listen URL` | The address of the page and API |
| `--rules FILE` | The rules file (the configuration's `/var/lib/vscp/...` is replaced by `vscpl2drv-llm-try-rules.json` here) |
| `--every SECONDS` | How often events are made up (5) |
| `--quiet` | No made-up events: only the API |
| `--debug` | Log each event, and show the model's own answers in the API |

With llama-server (see [../llama-server](../llama-server/)):

```bash
vscpl2drv-llm-try examples/home/vscpl2drv-llm.json --api openai --url http://127.0.0.1:8080 --model qwen2.5-3b
```

Then measure the model:

```bash
python3 tools/eval.py --url http://127.0.0.1:8095
```

## Use it for real

Copy the file to `/etc/vscp/vscpl2drv-llm.json`, change the GUIDs, zones and subzones to those of your nodes, remove what you do not have, and [add the driver to the daemon](../daemon/).
