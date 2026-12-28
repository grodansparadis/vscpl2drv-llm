# Sources and actions

What the model knows and what it may do come from two lists in the configuration: **sources** and **actions**. Both have names in plain language. These names are what the model reads and writes, so pick names people would say: *garage temperature*, *hall light on*.

## Sources

A source is one thing the driver watches: the temperature of one sensor, the state of one door contact. The driver keeps its last value and when it came, a history for [reports](reports.md), and it is what [rules](rules.md) test.

```json
"sources": [
  {
    "name": "garage temperature",
    "description": "the garage is not heated",
    "event": "VSCP_CLASS1_MEASUREMENT:VSCP_TYPE_MEASUREMENT_TEMPERATURE",
    "guid": "FF:FF:FF:FF:FF:FF:FF:FE:00:00:00:00:00:00:00:02",
    "sensor-index": 0,
    "decimals": 1,
    "normal": { "min": 2, "max": 35 },
    "expect-every": 900
  },
  {
    "name": "front door",
    "event": [ "VSCP_CLASS1_INFORMATION:VSCP_TYPE_INFORMATION_OPENED",
               "VSCP_CLASS1_INFORMATION:VSCP_TYPE_INFORMATION_CLOSED" ],
    "guid": "FF:FF:FF:FF:FF:FF:FF:FE:00:00:00:00:00:00:00:10",
    "states": { "VSCP_TYPE_INFORMATION_OPENED": "open",
                "VSCP_TYPE_INFORMATION_CLOSED": "closed" }
  }
]
```

| Key | What |
| --- | --- |
| `name` | The name. Unique; case does not matter |
| `description` | A few words more for the model: what it is, what the values mean (*"daylight in lux; below 50 it is dark"*) |
| `event` or `events` | One or a list of `"CLASS:TYPE"`: tokens (`VSCP_CLASS1_MEASUREMENT:VSCP_TYPE_MEASUREMENT_TEMPERATURE`), numbers (`10:6`) or `*` for any type (`VSCP_CLASS1_MEASUREMENT`, `20:*`). Without it the source takes any event of its GUID |
| `guid` | The GUID of the node. A byte can be `*` (any): `FF:FF:FF:FF:FF:FF:FF:FE:00:00:00:00:00:00:00:*` is any node of that interface. Without it: any node |
| `sensor-index`, `zone`, `subzone` | Only events with this sensor index (measurements), zone or subzone (CLASS1.INFORMATION and others with zone bytes) |
| `states` | Type → word. A source with states has a state, not a value: an OPENED event makes it `open`. Without `states` an event that is not a measurement gets its type as the state (`opened`, `turnon`) |
| `unit` | The unit text, when the one from the event's unit code is not what you want |
| `decimals` | Decimals of the value in what the model reads (the value itself is kept whole) |
| `normal` | `{"min": .., "max": ..}`, either or both: the normal range. [Reports](reports.md) tell what was outside it |
| `expect-every` | Seconds: an event should come at least this often. Reports tell when one did not |

Measurements of every measurement class are read with their unit: CLASS1.MEASUREMENT (10), the 64-bit float (60), string (65) and zone (65, 70, 85) forms, and the Level II classes 1040 and 1060. A temperature in kelvin, °C or °F keeps its unit.

The first source that fits an event takes it: put the narrow ones (with a sensor index) before the wide ones.

### The place and the nodes

Two more things help the model with your questions:

```json
"site": [
  "A one-family house with a garage and a garden.",
  "Nobody is home on weekdays between 08:00 and 16:00."
],
"nodes": {
  "FF:FF:FF:FF:FF:FF:FF:FE:00:00:00:00:00:00:00:01": "living room sensor"
}
```

`site` is a few lines about the place, put first in each question to the model. `nodes` names nodes. Events that fit no source are kept as **unnamed sources**, named from what they are and the node: *"temperature (sensor 0) of living room sensor"*, else with the GUID. The model can answer about them, but rules can only use named sources.

## Actions

An action is one event the driver may send, with a name. The model can only choose from these, by name, and the driver builds the event from the configuration, not from the model's answer.

```json
"actions": [
  {
    "name": "hall light on",
    "description": "turns on the light in the hall",
    "event": "VSCP_CLASS1_CONTROL:VSCP_TYPE_CONTROL_TURNON",
    "data": [ 0, 1, 1 ]
  },
  {
    "name": "living room lights",
    "description": "dims the living room lights to a level in percent (0 is off)",
    "event": "VSCP_CLASS1_CONTROL:VSCP_TYPE_CONTROL_CHANGE_LEVEL",
    "data": [ 0, 1, 3 ],
    "params": [ { "name": "level", "byte": 0, "min": 0, "max": 100, "description": "percent" } ]
  },
  {
    "name": "garage heater on",
    "event": "VSCP_CLASS1_CONTROL:VSCP_TYPE_CONTROL_TURNON",
    "data": [ 0, 2, 1 ],
    "confirm": true
  }
]
```

| Key | What |
| --- | --- |
| `name` | The name. Unique |
| `description` | What it does, for the model |
| `event` | `"CLASS:TYPE"`, tokens or numbers, both given. Or `class` and `type` apart |
| `data` | The data bytes: numbers or strings (`"0x10"`). For CLASS1.CONTROL they are usually `[ 0, zone, subzone ]` |
| `params` | Parameters the model fills in, each put into one data byte (below) |
| `guid` | Send with this GUID instead of the driver's |
| `confirm` | `true`: wait for a person to confirm (*Do it* on the chat page, or `/api/confirm/{id}`) |
| `priority` | VSCP priority 0 (highest) .. 7 |

A parameter:

| Key | What |
| --- | --- |
| `name` | Its name, as the model writes it (`level`) |
| `description` | What it is, with the unit |
| `byte` | The data byte it goes into. The data is made longer when needed |
| `min`, `max` | The range the model must keep to. A value outside it is refused, and the model is asked again |
| `scale` | The byte is `round(value × scale)`, default 1. A 0..100 % level as 0..255: `"max": 100, "scale": 2.55` |
| `default` | The value when the model leaves it out. Without a default the parameter must be given |

An action with no `params` takes none: a parameter the model makes up is refused.

To have the model never act, leave `actions` out or set `"commands": {"enable": false}`. It still answers questions, and [reports](reports.md) still come.

### How to find the events of your nodes

Look at the events in vscp-works-qt's session window, or in the driver's log with `"debug": true`, which logs each event with its source. The [VSCP specification](https://docs.vscp.org/spec/latest) lists the classes and types; the tokens are the names in `vscp-class.h` and `vscp-type.h`.
