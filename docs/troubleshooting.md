# Troubleshooting

## The driver does not start

The daemon's log, or the driver's, says why: a configuration mistake names the key, as in

```text
[vscpl2drv-llm] [error] actions[2]: 'event' must name a class and a type (no *)
```

Try the configuration without the daemon: `vscpl2drv-llm-try /etc/vscp/vscpl2drv-llm.json --quiet` reads it the same way and stops with the same message.

| Message | What to do |
| --- | --- |
| `'... is not a class token'` | A misspelled token. The tokens are in `vscp-class.h` and `vscp-type.h`, or use numbers: `"10:6"` |
| `Two sources are named ...` | Names must be unique, case ignored |
| `Unable to read ...` | A `token-file`, `api-key-file` or `cert-file` the daemon's user can not read ([Permissions](daemon.md#permissions)) |
| `http: https needs 'cert-file' and 'key-file'` | Give both, or listen on `http://` |
| `The rules file ..., rule 3: ...` | A rule in the rules file no longer fits the configuration (a source or action was renamed). Fix or remove the rule in the file while the driver is stopped |

## The model does not answer

```text
[vscpl2drv-llm] [warning] The model server is not reachable yet: Failed to connect to 127.0.0.1 port 11434
```

The model server is not running, or is at another address. Check it from the same computer:

```bash
curl http://127.0.0.1:11434/api/tags        # Ollama: lists the models
curl http://127.0.0.1:8080/v1/models        # llama-server and other OpenAI-style servers
```

| Problem | What to do |
| --- | --- |
| `The model server has no model 'qwen2.5:3b' (it has: ...)` | `ollama pull qwen2.5:3b`, or set `llm.model` to one of the names it has |
| Questions end with a timeout | The model is too slow for `llm.timeout`. Raise it, use a smaller model, or keep the model loaded (`keep-alive`). The first question after a start loads the model |
| `did not answer with JSON` | A server without structured output. Try `"json-mode": "object"`, or `"none"` for servers with neither; use an instruction-tuned model |
| `HTTP 400` from the server | The server does not take a JSON schema: set `"json-mode": "object"` |
| Answers are wrong about values | `GET /api/prompt` shows what the model gets: check the source has the value, and that its name and `description` say what it is |

## The model does the wrong thing

- Look at what the model sees: `GET /api/prompt`.
- Set `"debug": true`: the answers of `/api/ask` then hold `model-answers`, the model's own JSON, before the driver checked it.
- Make the names plain and different from each other: *hall light on* and *hall light off*, not *light 1* and *light 2*.
- Add a `description` to sources and actions that are not obvious.
- Use a bigger model. See [Choose and run a model](models.md), and measure with `tools/eval.py`.
- A command that should never be done by a sentence: take the action out, or mark it `"confirm": true`.

## A rule does not fire

- Is it enabled? Rules made from text are not, until you press *Enable the rule*.
- `GET /api/rules` shows `fired` and `last-fired`.
- Rules fire on **changes**: `below 3` fires when the value goes from 3 or more to below 3. A value that was already below when the rule was made fires only after it has been above again.
- A state rule fires when the source gets the state, not while it has it.
- `after`, `before` and `days` are local time on the computer of the daemon.
- `cooldown` (60 seconds unless set) holds the rule back after it has fired.
- With `"debug": true` each event is logged with the source that took it. An event that should be the source's but is logged as `no source` or `unnamed` has another GUID, class, type or sensor index than the source says.

## Events are not sent

- `GET /api/status`: `sent` counts the events given to the daemon.
- The driver gives its events to the daemon; the daemon sends them on. With vscp-mqtt-daemon the driver's `publish` topics decide where they go ([examples/daemon](https://github.com/grodansparadis/vscpl2drv-llm/tree/main/examples/daemon)).
- Check the data of the action: for CLASS1.CONTROL the bytes are usually `[0, zone, subzone]`, and the node must be set up to act on that zone and subzone.

## Reports

- No report: `reports.enable` and `at` or `interval`. `GET /api/status` shows `next-report`.
- A report without a model summary: `error` in the report says why. The findings are still there.
- The webhook fails: the log has the HTTP status. Check `webhook.url` from the computer of the daemon with `curl -d test <url>`.

## The chat page

- `401`: the page needs the token. It asks for it; clear the browser's site data to give a new one.
- It does not load from another computer: `http.listen` is `127.0.0.1` by default ([Use it with a VSCP daemon](daemon.md#the-chat-page-and-the-api)).
