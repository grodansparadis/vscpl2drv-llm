# Use it with a VSCP daemon

vscpl2drv-llm is a VSCP Level II driver: a VSCP daemon loads it and gives it events. It works with **vscp-tcpip-daemon** and **vscp-mqtt-daemon**. The daemon gives the driver every event that passes through it (from its other drivers and from clients). The driver keeps the last value of each [source](sources-actions.md#sources), runs the [rules](rules.md), and sends the events of [actions](sources-actions.md#actions) back to the daemon, which passes them on to your nodes like any other event.

## Add the driver to the daemon

Add an entry to the `drivers.level2` list in the daemon's configuration file (`/etc/vscp/vscpd.json` on Linux):

```json
"drivers": {
  "level2": [
    {
      "enable": true,
      "name": "llm",
      "path-driver": "/var/lib/vscp/drivers/level2/libvscpl2drv-llm.so",
      "path-config": "/etc/vscp/vscpl2drv-llm.json",
      "guid": "FF:FF:FF:FF:FF:FF:FF:F5:0A:00:00:00:00:00:00:00"
    }
  ]
}
```

| Key | What |
| --- | --- |
| `enable` | `true` to load the driver |
| `name` | A name for it in the daemon's log |
| `path-driver` | The driver library (`.so` on Linux, `.dylib` on macOS, `.dll` on Windows) |
| `path-config` | The driver's [configuration](configure.md) |
| `guid` | The driver's GUID. The events of actions and reports are sent with it (unless an action sets its own `guid`), and events with it that come back from the daemon are left out |

vscp-mqtt-daemon also wants an `mqtt` section in the entry; see its documentation. The driver itself does not use MQTT. `examples/daemon/` has whole entries for both daemons.

Restart the daemon. Its log, and the driver's own log, show the driver starting:

```text
[vscpl2drv-llm] [info] Started: model qwen2.5:3b at http://127.0.0.1:11434 (ollama), 6 sources, 7 actions, 2 rules (1 enabled), API at http://127.0.0.1:8095, reports on
```

A mistake in the configuration (an action without an event, a token that does not exist, two sources with the same name) stops the driver at once, with a message that says what is wrong. A model server that is not running is only a warning: the driver starts, collects values and runs the rules, and questions work as soon as the model server is up.

## Permissions

The daemon usually runs as the user `vscp`. That user needs to read the configuration and the secret files (`http.token-file`, `llm.api-key-file`, `reports.webhook.token-file`), and to write the rules file (`rules.file`, as in the examples `/var/lib/vscp/vscpl2drv-llm/rules.json`; the folder too, since the file is replaced on each change) and the log file if file logging is on:

```bash
sudo install -d -o vscp -g vscp -m 750 /var/lib/vscp/vscpl2drv-llm
sudo install -d -o root -g vscp -m 750 /etc/vscp/secrets
openssl rand -hex 24 | sudo tee /etc/vscp/secrets/llm-token >/dev/null
sudo chown root:vscp /etc/vscp/secrets/llm-token /etc/vscp/vscpl2drv-llm.json
sudo chmod 640 /etc/vscp/secrets/llm-token /etc/vscp/vscpl2drv-llm.json
```

## The chat page and the API

The driver serves its chat page and [API](api.md) on `http.listen`, by default `http://127.0.0.1:8095`: only programs on the same computer can reach it. To use it from other computers, listen on the network and set a token, or better put a reverse proxy with TLS in front ([Safety](safety.md#the-http-api)):

```json
"http": {
  "listen": "http://0.0.0.0:8095",
  "token-file": "/etc/vscp/secrets/llm-token"
}
```

The page asks for the token once and keeps it in the browser.

## Which events the driver sees

All of them: every event the daemon gives its drivers. Each source picks the events it wants by class, type, GUID and sensor index. Events of no source are kept too, as *unnamed sources* (up to `max-unnamed`), so the model can answer about a node you have not set up yet; set `unnamed-sources` to `false` to keep only your sources.
