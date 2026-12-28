# Examples

| Folder | What |
| --- | --- |
| [home](home/) | A house with Ollama: temperatures, light, humidity, a door, lights and a heater. Start here, and try it with `vscpl2drv-llm-try` without a daemon |
| [greenhouse](greenhouse/) | A greenhouse: a vent with an opening in percent (a parameter scaled to 0..255), a fan and a pump that wait for a confirmation, reports for the gardener |
| [llama-server](llama-server/) | The model in llama.cpp's llama-server (OpenAI-style API), with a systemd unit |
| [daemon](daemon/) | The driver's entry for vscp-tcpip-daemon and for vscp-mqtt-daemon |
| [rules](rules/) | A rules file for the home example, and the sentences that make the same rules |
| [ntfy](ntfy/) | Reports to a phone with ntfy, and other webhooks |
| [cli](cli/) | `vscp-ask.py`: questions, commands, rules and reports from a terminal |

`../tools/eval.py` measures how well a model works with a configuration: it sends a list of questions, commands and rule wishes and checks what the driver did. `../tools/eval-cases.json` fits the home example.
