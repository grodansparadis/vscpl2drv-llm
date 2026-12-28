# Reports

A report is a short summary of the last hours or days: what the values were, what was unusual. The driver computes the statistics and the findings itself; the model writes them in plain words.

```json
"reports": {
  "enable": true,
  "at": [ "07:00", "19:00" ],
  "window": 43200,
  "webhook": { "url": "https://ntfy.sh/my-house-reports", "format": "text" },
  "alarm-event": true
}
```

## When

`at` is a list of times of day (local time), `interval` a number of seconds (at least 60) from the last report. Give one of them. `window` is how far back a report looks, default a day (86400 seconds). A report can also be made at once, with *Make a report now* in the chat page or `POST /api/reports/run`.

## What is in it

For each source over the window (only the named sources, when there are any):

- measurements: how many readings, min, max, mean, the first and the last value;
- states: how many times each state came;
- sources without an event in the window, and how long ago their last one came.

And the **findings**, which the driver finds without the model:

- a value outside the source's `normal` range: *"garage temperature was down to 1.0 °C, below its normal 2.0 °C"*;
- a source with `expect-every` that has been quiet longer than that: *"No event from garage temperature for 17 min"*.

The model gets these, the `site` text and `reports.instructions`, and writes

| Field | What |
| --- | --- |
| `summary` | Two to five sentences |
| `notes` | Short points worth knowing |
| `unusual` | `true` when something needs attention. A report with findings is always unusual |

Without a model (`"use-llm": false`), or when the model is not there or does not answer, the report is made from the findings and statistics alone, with `error` saying why. A report always comes.

`reports.instructions` is for what the reports should say: *"Mention the garage only when it is below 5 °C. Say when the bathroom fan should have run."*

## Where it goes

- The **log**: each report, at level info.
- The **chat page** (Reports tab) and `GET /api/reports`: the last `keep` (50) reports.
- A **webhook** (`webhook.url`): an HTTP POST for each report. With `"format": "json"` (the default) the body is

  ```json
  { "time": 1798441200, "window": 43200, "summary": "...", "notes": ["..."], "findings": ["..."],
    "statistics": "...", "unusual": false, "error": "", "seconds": 31.4 }
  ```

  With `"format": "text"` the body is the summary, the notes and the findings as plain text, which ntfy shows as it is ([examples/ntfy](https://github.com/grodansparadis/vscpl2drv-llm/tree/main/examples/ntfy)). `headers` adds headers (`["Title: House report", "Priority: 3"]` for ntfy), and `token-file` adds `Authorization: Bearer` with the token in the file.
- An **alarm event** when the report is unusual and `alarm-event` is set: CLASS1.ALARM, type 2 (Alarm occurred), data `[index, zone, subzone]`, with the driver's GUID. `"alarm-event": true` sends `[0, 0, 0]`; `{"index": 1, "zone": 4, "subzone": 0}` sets the bytes. The [vscpl2drv-alarm](https://github.com/grodansparadis/vscpl2drv-alarm) driver can pick it up and send an e-mail, an SMS or a Telegram message.
