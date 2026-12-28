# vscpl2drv-llm

vscpl2drv-llm is a VSCP Level II driver that puts a language model between people and a VSCP system. The model runs on your own computer or on one in your network, in [Ollama](https://ollama.com) or in any server with an OpenAI-style API (llama.cpp's `llama-server`, LM Studio, vLLM, LocalAI). Nothing goes to the internet unless you point the driver there.

The driver runs in **vscp-tcpip-daemon** or **vscp-mqtt-daemon**. It sees every event that passes through the daemon, knows what each of your sensors last said, and can send events back. With it you can:

- **Ask questions** in plain language: *"How warm is it in the garage?"*, *"Is the front door open?"*, *"Was it cold in the night?"* The model answers from the values the driver has collected, and says so when a value is old or missing.
- **Give commands**: *"Turn on the hall light"*, *"Dim the living room to 30 percent"*. The model may only pick from the [actions](sources-actions.md#actions) you have set up. The driver checks each one and its parameters before it sends an event, and actions you mark can wait for a confirmation.
- **Make rules** from a sentence: *"When the front door opens after 22:00, turn on the hall light"*. The model writes the rule as JSON. The driver checks it and keeps it, disabled until you enable it. From then on the [rule](rules.md) runs in the driver itself, without the model: fast, and the same every time.
- **Get reports**: a short summary of the last hours or days at set times, written by the model from statistics the driver computes, with what was unusual (a value outside its normal range, a sensor that went quiet). [Reports](reports.md) go to the log, to a webhook (ntfy, Home Assistant, Slack ...) and as a VSCP alarm event when something is unusual.

You talk to it through a small chat page the driver serves, or through its [HTTP API](api.md) from scripts, a phone shortcut or another program.

```text
 people ──► chat page / HTTP API ──► vscpl2drv-llm ──► model server (Ollama, llama-server ...)
                                          │  ▲
                              events out  ▼  │  events in
                               vscp-tcpip-daemon / vscp-mqtt-daemon ──► your VSCP nodes
```

## How it fits together

- **[Sources](sources-actions.md#sources)** name what the driver watches: *"garage temperature"* is the temperature events of one node. You give names, normal ranges and how often events should come. Events of other nodes are also listed for the model, with names made from their class, type and node.
- **[Actions](sources-actions.md#actions)** name what it may do: *"hall light on"* is one CLASS1.CONTROL TurnOn event to zone 1, subzone 1. An action can have parameters (a level 0..100 into a data byte).
- **The model** gets, with each question, a description of the place, the actions, the last value of each source, and what kind of answer to write (JSON, with a schema the server enforces). It never sends events itself: it answers, and the driver acts on the answer only after checking it.

## Quick start

1. [Install](install.md) the driver and [a model server](models.md): `ollama pull qwen2.5:3b`.
2. Copy `examples/home/vscpl2drv-llm.json` and change the sources and actions to your nodes.
3. [Add the driver to the daemon](daemon.md), restart it and open <http://127.0.0.1:8095>.

To try it without a daemon or any nodes, run `vscpl2drv-llm-try`: it loads the driver, feeds it made-up events of a house, and prints the events it sends ([Examples](examples.md#try-it-without-a-daemon)).

## What to expect

A model that runs on an ordinary computer without a graphics card is small, and slow: here an answer took 20 to 50 seconds with a 3B model on a six-core desktop CPU from 2012, and half that with a 1.5B model; with a graphics card it is a second or two. Small models do well with questions and commands, and well enough with rules when they are given examples, which the driver gives. They do get things wrong. That is why the driver checks every answer, runs nothing that is not configured, and keeps new rules disabled until you have read them. See [Choose and run a model](models.md) for sizes, speeds and measured results, and [Safety](safety.md).

## License

MIT. Part of the [VSCP project](https://www.vscp.org).
