# Examples

The [examples folder](https://github.com/grodansparadis/vscpl2drv-llm/tree/main/examples) (installed in `/usr/share/vscpl2drv-llm/examples/`) has

| Example | What |
| --- | --- |
| [home](https://github.com/grodansparadis/vscpl2drv-llm/tree/main/examples/home) | A house with Ollama: temperatures, light, humidity, a front door, lights, a dimmer and a heater that waits for a confirmation |
| [greenhouse](https://github.com/grodansparadis/vscpl2drv-llm/tree/main/examples/greenhouse) | A vent opening in percent scaled to a byte, a fan with own state words, a pump that waits, instructions for answers and reports, the page on the network with a token |
| [llama-server](https://github.com/grodansparadis/vscpl2drv-llm/tree/main/examples/llama-server) | The model in llama.cpp's llama-server, with a systemd unit |
| [daemon](https://github.com/grodansparadis/vscpl2drv-llm/tree/main/examples/daemon) | The driver's entry for vscp-tcpip-daemon and vscp-mqtt-daemon |
| [rules](https://github.com/grodansparadis/vscpl2drv-llm/tree/main/examples/rules) | A rules file, and the sentences that make the same rules |
| [ntfy](https://github.com/grodansparadis/vscpl2drv-llm/tree/main/examples/ntfy) | Reports to a phone, and other webhooks |
| [cli](https://github.com/grodansparadis/vscpl2drv-llm/tree/main/examples/cli) | `vscp-ask.py`, a client for the terminal |

## Try it without a daemon

`vscpl2drv-llm-try` opens the driver with a configuration, plays made-up events for its sources (measurements that drift, doors that open and close), and prints each event the driver sends. Open the chat page or use the API while it runs; Ctrl-C stops it.

```bash
vscpl2drv-llm-try examples/home/vscpl2drv-llm.json --every 2
```

| Option | What |
| --- | --- |
| `--url URL` | The model server (`llm.url`) |
| `--api ollama\|openai` | `llm.api` |
| `--model NAME` | `llm.model` |
| `--json-mode schema\|object\|none` | `llm.json-mode` |
| `--listen URL` | `http.listen` |
| `--token TOKEN` | `http.token` instead of the configuration's (`""`: none) |
| `--rules FILE` | `rules.file`. A path in `/var/lib/vscp/` in the configuration becomes `vscpl2drv-llm-try-rules.json` in the current folder |
| `--every SECONDS` | How often events are played (5) |
| `--quiet` | No events: only the API |
| `--debug` | Log each event; the API shows the model's own answers |

## From the terminal

```bash
examples/cli/vscp-ask.py "How warm is it in the garage?"
examples/cli/vscp-ask.py                 # a conversation
examples/cli/vscp-ask.py --state
examples/cli/vscp-ask.py --rules
examples/cli/vscp-ask.py --enable r3
examples/cli/vscp-ask.py --report
```

`VSCP_LLM_URL` and `VSCP_LLM_TOKEN` (or `VSCP_LLM_TOKEN_FILE`) give the address and the token. A command that waits for a confirmation is asked about in the terminal.

## From a script

Every answer is JSON ([HTTP API](api.md)), so a shell script, Node-RED or a phone shortcut can ask:

```bash
curl -s -m 300 -H 'Content-Type: application/json' \
     -d '{"text": "Is any window open?"}' http://127.0.0.1:8095/api/ask | jq -r .reply
```

and buttons can run actions directly, without the model:

```bash
curl -s -H 'Content-Type: application/json' -d '{"name": "porch light off"}' http://127.0.0.1:8095/api/run
```
