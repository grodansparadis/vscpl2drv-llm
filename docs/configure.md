# Configuration reference

The configuration is one JSON file, given to the daemon in `path-config` (and to `vscpl2drv-llm-try` on its command line). Comments (`//` and `/* */`) are allowed. Every key is optional; the defaults are in the tables. `resources/vscpl2drv-llm.json` (installed as `/usr/share/vscpl2drv-llm/vscpl2drv-llm.json`) has every key with its default.

A wrong key value stops the driver with a message naming it. Keys the driver does not know are ignored, so check the spelling when a setting seems to do nothing.

## Top level

| Key | Default | What |
| --- | --- | --- |
| `debug` | `false` | Log each event and which source took it, at level debug (and lower the log levels to debug). The API also shows the model's own answers (`model-answers`) |
| `language` | `"English"` | The language of the answers and reports |
| `site` | | A text, or a list of lines, about the place: put first in every question to the model |
| `instructions` | | A text, or a list of lines, more for the model: *"Call the living room 'the lounge'."* |
| `nodes` | | GUID → name of a node, for the names of unnamed sources |
| `sources` | | The [sources](sources-actions.md#sources) |
| `actions` | | The [actions](sources-actions.md#actions) |
| `unnamed-sources` | `true` | Keep events of no source as unnamed sources |
| `max-unnamed` | `100` | The most unnamed sources kept |
| `history-size` | `20000` | Readings kept for reports (all sources together) |
| `history-age` | `172800` | Seconds readings are kept (two days). Make it at least `reports.window` |
| `queue-size` | `10000` | Events waiting to be looked at; more are dropped (and counted) |
| `stats-interval` | `3600` | Seconds between statistics lines in the log; `0` never |

## `llm`: the model server

| Key | Default | What |
| --- | --- | --- |
| `api` | `"ollama"` | `"ollama"` (its `/api/chat`) or `"openai"` (`/v1/chat/completions`: llama-server, LM Studio, vLLM, LocalAI, cloud APIs) |
| `url` | `"http://127.0.0.1:11434"` | The server, without the path |
| `model` | `"qwen2.5:3b"` | The model's name on the server |
| `api-key`, `api-key-file` | | Sent as `Authorization: Bearer`. Use the file (one line) |
| `timeout` | `180` | Seconds one answer may take |
| `temperature` | `0.1` | Low is steady; leave it low |
| `max-tokens` | `800` | The longest answer |
| `context-size` | `8192` | Ollama's `num_ctx`: the prompt must fit. `0`: the model's default |
| `json-mode` | `"schema"` | `"schema"`: the server must keep to the JSON schema of the answer. `"object"`: any JSON object. `"none"`: plain text (the JSON is found in it), for servers with neither |
| `keep-alive` | | Ollama: how long the model stays loaded after a question (`"30m"`, `"-1"` for always) |
| `tls-verify` | `true` | Check the server's certificate (https) |

## `http`: the chat page and the API

| Key | Default | What |
| --- | --- | --- |
| `enable` | `true` | Serve the page and the API |
| `listen` | `"http://127.0.0.1:8095"` | Address and port. `https://` needs `cert-file` and `key-file` |
| `token`, `token-file` | | The API token ([API](api.md)). Use the file |
| `web-page` | `true` | Serve the chat page at `/` |
| `cert-file`, `key-file` | | PEM certificate and key for `https://` |

## `commands`

| Key | Default | What |
| --- | --- | --- |
| `enable` | `true` | The model may do actions |
| `confirm` | `false` | Every action waits for a confirmation |
| `max-actions` | `5` | The most actions per question |
| `confirm-time` | `300` | Seconds a command waits for its confirmation |

## `rules`

| Key | Default | What |
| --- | --- | --- |
| `enable` | `true` | Rules are made and run |
| `file` | | Where the rules are kept, as `/var/lib/vscp/vscpl2drv-llm/rules.json`. Without it the rules are kept only while the driver runs |
| `auto-enable` | `false` | Rules made from text run at once |
| `max-rules` | `200` | The most rules |
| `default-cooldown` | `60` | Seconds between two firings of a rule without its own `cooldown` |

## `reports`

| Key | Default | What |
| --- | --- | --- |
| `enable` | `false` | Make reports |
| `interval` | | Seconds between reports (at least 60) |
| `at` | | Times of day: `["07:00", "19:00"]` |
| `window` | `86400` | Seconds a report looks back |
| `use-llm` | `true` | The model writes the summary; else the findings alone |
| `instructions` | | More for the model about the reports: a text or a list of lines |
| `keep` | `50` | Reports kept for the page and `/api/reports` |
| `webhook.url` | | POST each report here |
| `webhook.format` | `"json"` | `"json"` or `"text"` |
| `webhook.headers` | | `["Name: value", ...]` |
| `webhook.token-file` | | Adds `Authorization: Bearer` |
| `alarm-event` | `false` | `true`, or `{"index": 0, "zone": 0, "subzone": 0}`: a CLASS1.ALARM event when a report is unusual |

## `logging`

| Key | Default | What |
| --- | --- | --- |
| `console-enable` | `true` | Log to the console (the daemon's output) |
| `console-level` | `"info"` | `trace`, `debug`, `info`, `warning`, `error`, `critical`, `off` |
| `console-pattern` | `"[vscpl2drv-llm %c] [%^%l%$] %v"` | [spdlog pattern](https://github.com/gabime/spdlog/wiki/3.-Custom-formatting) |
| `file-enable` | `false` | Log to a file |
| `file-level` | `"info"` | As `console-level` |
| `file-pattern` | as the console | |
| `file-path` | `"/var/log/vscp/vscpl2drv-llm.log"` | |
| `file-max-size` | `5242880` | Bytes before the file is rotated |
| `file-max-files` | `7` | Rotated files kept |
