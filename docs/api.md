# HTTP API

The chat page uses this API, and so can scripts, phone shortcuts, Node-RED and other programs. It is served on `http.listen` (default `http://127.0.0.1:8095`). Bodies are JSON.

With a token set (`http.token` or `http.token-file`), every `/api/` request needs it:

```text
Authorization: Bearer <token>
```

or the answer is `401`. The chat page at `/` loads without the token and asks for it.

Errors are answered with a status and `{"error": "what was wrong"}`:

| Status | When |
| --- | --- |
| `400` | The request is wrong: no text, an action or rule that does not check out |
| `401` | No token, or the wrong one |
| `404` | No such path, rule or waiting command |
| `502` | The model server did not answer, or did not answer with JSON twice |
| `503` | Too many questions wait for the model (16) |

Questions and reports wait for the model: an answer can take a minute or more on a small computer. Give the client a long timeout. They are answered one at a time, in order.

## Ask

### `POST /api/ask`

```json
{ "text": "Turn on the hall light", "session": "kitchen-tablet" }
```

`session` is optional: questions with the same session see the last turns of the conversation (for 30 minutes). The answer:

```json
{
  "reply": "Done: hall light on.",
  "done": [ "hall light on" ],
  "errors": [],
  "pending": [ { "id": "c3", "text": "garage heater on", "expires": 1798464600 } ],
  "rule": null,
  "seconds": 18.5
}
```

| Field | What |
| --- | --- |
| `reply` | The answer for the person |
| `done` | Actions sent |
| `errors` | What the model asked for that was not done, and why |
| `pending` | Actions waiting for a confirmation, by id |
| `rule` | The rule made (disabled unless `rules.auto-enable`), with `description`, or `null` |
| `seconds` | How long the answer took |
| `model-answers` | Only with `"debug": true`: the model's own JSON answers |

### `POST /api/confirm/{id}`, `POST /api/cancel/{id}`

Send, or drop, a waiting command. Confirm answers `{"done": [...], "errors": [...]}`; `404` when it has expired or was done.

### `POST /api/run`

```json
{ "name": "living room lights", "params": { "level": 30 } }
```

Runs one action at once, without the model and without a confirmation: for buttons and scripts. Checked like any action (`400` when it is wrong).

## What the driver knows

| Request | Answer |
| --- | --- |
| `GET /api/status` | The model, counts of sources, actions and rules, and statistics: events received and sent, questions, rules fired, model requests and failures, the last answer's seconds, the next report |
| `GET /api/state` | Each source: name, value or state, unit, when it came |
| `GET /api/actions` | The actions with their parameters |
| `GET /api/prompt` | The system prompt the model gets now (text). To see what the model sees |

## Rules

| Request | What |
| --- | --- |
| `GET /api/rules` | All rules, each with `id`, `enabled`, `fired`, `last-fired` and a `description` |
| `POST /api/rules` `{"text": "..."}` | A rule from a sentence, by the model. `201` and the answer of `/api/ask`, `422` when no rule came of it |
| `POST /api/rules` `{"rule": {...}}` | A rule in [JSON](rules.md#rules-in-json). `201` and the rule, or `400` with what is wrong |
| `POST /api/rules/{id}/enable`, `/disable` | Turn a rule on or off |
| `DELETE /api/rules/{id}` | Delete it |

## Reports

| Request | What |
| --- | --- |
| `GET /api/reports` | The last reports, the newest last |
| `POST /api/reports/run` | Make a report now; answers with it when it is done. It goes to the webhook and as an alarm event too, like any report |

## Examples

```bash
T="Authorization: Bearer $(cat /etc/vscp/secrets/llm-token)"
curl -s -H "$T" http://127.0.0.1:8095/api/state
curl -s -m 300 -H "$T" -H 'Content-Type: application/json' \
     -d '{"text": "Is the front door open?"}' http://127.0.0.1:8095/api/ask
curl -s -H "$T" -H 'Content-Type: application/json' \
     -d '{"name": "hall light off"}' http://127.0.0.1:8095/api/run
```

`examples/cli/vscp-ask.py` is a client for the terminal: `vscp-ask.py "How warm is it in the garage?"`.
