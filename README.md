# vscpl2drv-llm

[![Linux](https://github.com/grodansparadis/vscpl2drv-llm/actions/workflows/build-linux.yml/badge.svg)](https://github.com/grodansparadis/vscpl2drv-llm/actions/workflows/build-linux.yml)
[![macOS](https://github.com/grodansparadis/vscpl2drv-llm/actions/workflows/build-macos.yml/badge.svg)](https://github.com/grodansparadis/vscpl2drv-llm/actions/workflows/build-macos.yml)
[![Windows](https://github.com/grodansparadis/vscpl2drv-llm/actions/workflows/build-windows.yml/badge.svg)](https://github.com/grodansparadis/vscpl2drv-llm/actions/workflows/build-windows.yml)
[![Raspberry Pi](https://github.com/grodansparadis/vscpl2drv-llm/actions/workflows/build-raspberry-pi.yml/badge.svg)](https://github.com/grodansparadis/vscpl2drv-llm/actions/workflows/build-raspberry-pi.yml)

**Documentation:** <https://grodansparadis.github.io/vscpl2drv-llm/>

**Talk to your VSCP system in plain language**, through a language model that runs on your own computer.

vscpl2drv-llm is a VSCP Level II driver for [vscp-tcpip-daemon](https://github.com/grodansparadis/vscp-tcpip-daemon) and [vscp-mqtt-daemon](https://github.com/grodansparadis/vscp-mqtt-daemon). It sees the events that pass through the daemon, keeps the last value of each sensor, and puts a local model ([Ollama](https://ollama.com), llama.cpp's `llama-server`, or any OpenAI-style server) between people and the system:

- **Questions**: *"How warm is it in the garage?"*, *"Is the front door open?"*
- **Commands**: *"Turn on the hall light"*, *"Dim the living room to 30 percent"*. Only the actions you configure, checked before any event is sent, and the ones you mark wait for a confirmation.
- **Rules from a sentence**: *"When the front door opens after 22:00, turn on the hall light"*. The model writes the rule; the driver checks it, keeps it disabled until you enable it, and runs it itself, without the model.
- **Reports**: a summary of the last hours at set times, with what was unusual, to the log, a webhook (ntfy, Home Assistant ...) and as a VSCP alarm event.

It serves a small chat page and an [HTTP API](docs/api.md).

![The chat page](docs/images/chat.png)

*The chat page with `vscpl2drv-llm-try`'s made-up values. The answers are Qwen2.5 3B's, on a CPU.*

## Quick start

```bash
ollama pull qwen2.5:3b
vscpl2drv-llm-try examples/home/vscpl2drv-llm.json     # the driver with made-up events, no daemon needed
```

and open <http://127.0.0.1:8095>. Then [add it to your daemon](docs/daemon.md) with your own [sources and actions](docs/sources-actions.md).

## Documentation

The manual is in [docs/](docs/README.md) and at <https://grodansparadis.github.io/vscpl2drv-llm/>, also as a [PDF](https://github.com/grodansparadis/vscpl2drv-llm/releases/download/docs-latest/vscpl2drv-llm.pdf):

[Install](docs/install.md) · [Models](docs/models.md) · [Daemon](docs/daemon.md) · [Sources and actions](docs/sources-actions.md) · [Talk to it](docs/using.md) · [Rules](docs/rules.md) · [Reports](docs/reports.md) · [API](docs/api.md) · [Safety](docs/safety.md) · [Configuration](docs/configure.md) · [Examples](examples/README.md) · [Troubleshooting](docs/troubleshooting.md)

## Build

```bash
sudo apt install build-essential cmake pkg-config libcurl4-openssl-dev libssl-dev libexpat1-dev
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DVSCPL2DRV_LLM_BUILD_TESTS=ON
cmake --build build -j4
(cd build && ctest --output-on-failure)
sudo cmake --install build
```

macOS and Windows: see [Install and build](docs/install.md).

## License

MIT, see [LICENSE](LICENSE). Part of the [VSCP project](https://www.vscp.org).
