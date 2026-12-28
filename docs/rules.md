# Rules

A rule does something by itself: when a source changes, or at a time of day. Rules are made from a sentence by the model, or written as JSON. Either way they run **in the driver, without the model**: a rule fires within a second of the event, and does the same every time.

## Rules from a sentence

Write the wish in the chat, or send it to `POST /api/rules` as `{"text": "..."}`:

> When the front door opens after 22:00, turn on the hall light
> If the garage gets colder than 3 degrees, start the garage heater
> Every night at 23:30 turn off the porch light
> Turn off the hall light when the front door closes, but only on weekdays
> When it gets dark, turn on the porch light

The model writes the rule in JSON. The driver checks it like any rule (below) and, when it is right, keeps it **disabled**: it shows the rule as it understands it, made from the JSON and not from the model's words,

> When front door is open, after 22:00: hall light on

and you enable it when it is what you meant. With `rules.auto-enable` set, rules made from text run at once. Do that only when you trust the model with every action in the configuration.

When the rule is wrong (a source that does not exist, a state the source does not have), the model is told what was wrong and gets one more try. When that fails too, no rule is made and the chat shows why.

### Tips for small models

- Use the names of the sources and actions, or words close to them. *"the garage"* works for *garage temperature*, since it is the only source with *garage* in its name.
- One trigger per rule. *"When the door opens or the light goes on"* is two rules.
- Say times as times: *"after 22:00"*, not *"late"*.
- A `description` on a source helps: *"daylight in lux; below 50 it is dark"* lets the model turn *"when it gets dark"* into *below 50*.

## Rules in JSON

```json
{
  "name": "door light at night",
  "when": { "source": "front door", "state": "open" },
  "after": "22:00",
  "before": "06:00",
  "days": [ "weekdays" ],
  "only-if": [ { "source": "outdoor light", "below": 50 } ],
  "cooldown": 300,
  "then": [ { "name": "hall light on" } ]
}
```

| Key | What |
| --- | --- |
| `name` | A short name |
| `when` | The trigger: `source` and at most one test, below |
| `at` | Instead of `when`: `"HH:MM"`, every day at that time |
| `only-if` | Tests of other sources (or the same), all true now, or nothing is done |
| `after`, `before` | Local time `"HH:MM"`: only between them. `"after": "22:00", "before": "06:00"` is the night; the night of Monday is Monday's, also after midnight |
| `days` | `["mon", "tue", ...]`, `["weekdays"]`, `["weekend"]` or `["every day"]` |
| `cooldown` | Least seconds between two firings, default `rules.default-cooldown` (60) |
| `then` | Actions, with parameters: `[{"name": "living room lights", "params": {"level": 30}}]` or only names: `["hall light on"]`. At most 10 |
| `enabled` | `true` or `false` |

A test:

| Test | Fires when |
| --- | --- |
| `{"source": "front door", "state": "open"}` | the source gets this state (it was another state or none) |
| `{"source": "garage temperature", "below": 3}` | the value goes below 3 (it was 3 or more, or there was none) |
| `{"source": "bathroom humidity", "above": 80}` | the value goes above 80 |
| `{"source": "front door"}` | any event of the source |

Rules fire on changes: a temperature that stays below 3 fires once when it goes below and again only after it has been above 3. In `only-if` the tests are of the value now: `"below": 50` is true while the value is below 50.

A rule can only use **named** sources, the ones in the configuration: unnamed sources come and go with their events, and a rule on one would not load at the next start.

Send a rule in JSON with `POST /api/rules` and `{"rule": {...}}`. The driver checks it at once and answers with the rule, or with what is wrong. `examples/rules/rules.json` has a set of rules for the home example.

## What is checked

Every rule, from the model or from you, when it is made and when the rules file is loaded:

- each source exists and is named, and a state word is one of the source's `states`;
- each action exists, and its parameters are the action's, inside their ranges;
- `when` or `at`, not both; at most one test in each;
- times are `HH:MM`, days are day names.

The model can only make rules of the actions in the configuration, with the same checks as a command. It can not make a rule that does something you have not set up.

## The rules file

The rules are kept in `rules.file` (set it, as `/var/lib/vscp/vscpl2drv-llm/rules.json`): a JSON list of rules, written each time a rule is made, changed or deleted (to a new file, then renamed, so a crash does not leave half a file). You can edit it while the driver is stopped. Without `rules.file` the rules are kept only while the driver runs: they are gone at the next start.

`rules.max-rules` (200) is the most rules kept. With `"rules": {"enable": false}` no rules are made or run.
