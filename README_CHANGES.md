# Changes

## v26.12.0 - 2026-12-29

The first version.

- A VSCP Level II driver for vscp-tcpip-daemon and vscp-mqtt-daemon with a local language model: Ollama (`/api/chat`) or an OpenAI-style server (`/v1/chat/completions`: llama-server, LM Studio, vLLM, LocalAI).
- Questions answered from the last value of each source; commands from the configured actions only, with parameters checked against their ranges and confirmations for marked actions; rules made from a sentence, checked, kept disabled until enabled, and run in the driver without the model; reports at set times with statistics and findings computed by the driver, to the log, a webhook and as a CLASS1.ALARM event.
- The answer's JSON schema is made from the configuration (source names, state words, days, each action with only its own parameters and their ranges), so a server with structured output only lets the model write names and parameters that exist. A wrong answer is sent back to the model once with what was wrong.
- A chat page and an HTTP API, with a token and TLS.
- `vscpl2drv-llm-try`: the driver with made-up events, without a daemon. `tools/eval.py`: measures how well a model works with a configuration.
- Examples: a house, a greenhouse, llama-server with a systemd unit, the daemon entries, rules, ntfy, a terminal client.
- Docs: link to the documentation at the top of the README
- Packages: Debian packages for amd64, arm64 and armhf (also in the VSCP apt repository, https://apt.vscp.org), tar.gz for Linux and macOS and a ZIP for Windows. A version tag makes the release (`.github/workflows/release.yml`; run by hand it is a dry run).
