# Talk to it

Open the chat page at the driver's address, by default <http://127.0.0.1:8095>.

![The chat page](images/chat.png)
 Type a question or a command and press Enter. On the side are three tabs:

- **Now**: each source with its last value or state and when it came.
- **Rules**: the rules, with Enable, Disable and Delete.
- **Reports**: the latest reports, and *Make a report now*.

The same things can be done from scripts and other programs through the [HTTP API](api.md). `examples/cli/vscp-ask.py` is a small client for the terminal.

## Questions

Ask about what the driver knows:

> How warm is it in the garage?
> *It is 4.5 °C in the garage.*

> Is the front door open?
> *No, the front door is closed (since 14:02).*

The model reads, with each question, the last value of each source and when it came, so it can say a value is old. It does not see the history: *"what was the lowest temperature tonight"* is answered from the last value only. Reports have the history (min, max, mean, how often each state came), and a report can be made at any time with *Make a report now*.

A conversation in the chat page is a **session**: the last few questions and answers go with the next question, so *"and in the living room?"* works. A session is forgotten after 30 minutes without a question.

## Commands

> Turn on the hall light
> *Done: hall light on.*  ✓ hall light on

> Dim the living room lights to 30 percent and turn on the porch light
> *Done.*  ✓ living room lights (level 30)  ✓ porch light on

The green tags show what the driver did: those events have gone to the daemon. Only [actions](sources-actions.md#actions) you have configured can be done, at most `commands.max-actions` per question.

When the model names an action that does not exist, or a parameter out of its range, the driver does not send anything. It tells the model what was wrong, and the model gets one more try. What still fails is shown in red, and nothing of it is sent:

> Turn on the attic light
> *There is no light in the attic I can turn on.*

### Confirmations

An action with `"confirm": true`, or every action when `commands.confirm` is set, waits:

> Start the garage heater
> *The garage heater will be turned on. This waits for your confirmation: garage heater on.*
> \[Do it] \[Cancel]

Nothing is sent until *Do it* is pressed (or `POST /api/confirm/{id}`). A confirmation waits `commands.confirm-time` seconds, by default five minutes.

## Rules

A wish for something to happen later, or each time something happens, becomes a rule:

> When the front door opens after 22:00, turn on the hall light
> *A rule: when the front door is open after 22:00, hall light on.*
> 📋 When front door is open, after 22:00: hall light on  \[Enable the rule]

Read the rule the driver shows (it is made from the rule itself, not from the model's words) and press *Enable the rule* when it is what you meant. See [Rules](rules.md).

## Language

`language` sets the language of the answers (`"Svenska"`, `"Deutsch"` ...). Questions can be in any language the model knows. Source and action names are what they are in the configuration: a model works best when they are in the language people use.
