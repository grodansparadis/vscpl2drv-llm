# Reports to your phone with ntfy

[ntfy](https://ntfy.sh) sends push messages to a phone from an HTTP POST. Run your own server, or use ntfy.sh with a topic name nobody can guess (anyone who knows the topic can read it).

```json
"reports": {
  "enable": true,
  "at": [ "07:00", "19:00" ],
  "window": 43200,
  "webhook": {
    "url": "https://ntfy.example.com/house-reports",
    "format": "text",
    "headers": [ "Title: House report", "Tags: house" ],
    "token-file": "/etc/vscp/secrets/ntfy-token"
  }
}
```

- `"format": "text"`: the report as text, which ntfy shows as the message.
- `token-file`: an ntfy access token (`ntfy token add`), sent as `Authorization: Bearer`. Leave it out for a topic without access control.
- Install the ntfy app and subscribe to the topic.

For a louder message when something is unusual, send unusual reports to the [vscpl2drv-alarm](https://github.com/grodansparadis/vscpl2drv-alarm) driver instead: set `"alarm-event": true`, and give vscpl2drv-alarm a rule that matches CLASS1.ALARM type 2 from this driver's GUID. It can send e-mail, Telegram, Signal and SMS.

## Home Assistant, Slack, others

Any service that takes a POST works:

- **Home Assistant**: a webhook trigger (`https://ha.local:8123/api/webhook/<id>`) with `"format": "json"`; the automation reads `trigger.json.summary` and `trigger.json.unusual`.
- **Slack, Mattermost, Discord**: they want JSON of their own (`{"text": ...}`); put a small relay in between, or use ntfy.
