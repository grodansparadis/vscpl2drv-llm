# Choose and run a model

The driver needs a model server: a program that runs a language model and answers over HTTP. It does not include one.

## The server

| Server | `llm.api` | Good for |
| --- | --- | --- |
| [Ollama](https://ollama.com) | `ollama` | The easy start: one install, `ollama pull <model>`, models load and unload by themselves. Linux, macOS, Windows |
| [llama.cpp](https://github.com/ggml-org/llama.cpp) `llama-server` | `openai` | Small computers and a Raspberry Pi: one program, a GGUF model file, little memory ([examples/llama-server](https://github.com/grodansparadis/vscpl2drv-llm/tree/main/examples/llama-server)) |
| LM Studio, vLLM, LocalAI, Jan | `openai` | What you already run. vLLM for a server with a big graphics card |

All of them can make the model keep to a JSON schema (`"json-mode": "schema"`, the default). Use it: the driver builds the schema from your configuration, so the model can only write the names of your sources, their state words, your actions, and for each action only its own parameters, inside their ranges. It is the biggest single help for small models: with it, Qwen2.5 3B went from 9 to 11 of the 11 test cases below. A server that refuses the schema (an HTTP 400 at each question) can use `"object"` (any JSON object) or `"none"`.

The server can run on another computer in your network: give its address in `llm.url`. Ollama listens only on `127.0.0.1` until you set `OLLAMA_HOST=0.0.0.0`.

## The model

Use an **instruction-tuned** model (the *instruct* or *chat* ones) that is good at following a format. The driver was measured with Qwen2.5 Instruct, in sizes 1.5B and 3B, as Q4_K_M GGUF files (below). Others in the same class are Llama 3.2 3B Instruct, Phi-3.5 mini, Gemma 2 2B and Qwen2.5 7B; measure them with your own configuration before you rely on them.

| Size | File (Q4_K_M) | Memory | Notes |
| --- | --- | --- | --- |
| 1.5B | 1.1 GB | about 1.5 GB | Questions and commands; most rules. Twice as fast as 3B: for a small or old computer |
| 3B | 2.1 GB | 2.3 GB (measured) | Questions, commands and rules: the recommended start on a CPU |
| 7B, 8B | 4.5 to 5 GB | 6 to 8 GB | Better with long sentences and odd wording; slow without a graphics card |
| 14B and more | 9 GB and up | | With a graphics card |

The memory is what the model server uses with the model and an 8192 token context. Ollama's names: `qwen2.5:1.5b`, `qwen2.5:3b`, `qwen2.5:7b`, `llama3.2:3b`, `phi3.5`, `gemma2:2b`.

## Speed

Each question is one answer of the model, sometimes two (when the first was wrong). The time is mostly the answer's length: a reply and a rule in JSON is 50 to 150 tokens.

Measured with `tools/eval.py` on a six-core desktop CPU from 2012 (AMD FX-6350, no graphics card, llama-server with 4 threads):

| Model | Median answer | Passed |
| --- | --- | --- |
| Qwen2.5 3B Instruct Q4_K_M | 35 s (20 s for a question, 35 to 50 s for a rule) | 11 of 11, in each of four runs |
| Qwen2.5 1.5B Instruct Q4_K_M | 15 s (10 s for a question, 20 to 30 s for a rule) | 10 of 11 |

The 1.5B model's miss: *"Turn off the hall light when the front door closes, but only on weekdays"* turned the hall light off at once instead of making a rule. A small model can take a wish for later as a command now. That is one more reason to mark the actions that matter `"confirm": true`.

The first question after the model server starts takes longer (50 to 90 s here): the server reads the whole prompt once.

This CPU is old: a newer one is several times faster, and with a graphics card that holds the model an answer takes a second or two. The [reports](reports.md) are not in a hurry; for questions and commands, a 3B model on a CPU is usable, if not quick.

What makes it faster:

- **Keep the model loaded**: `"keep-alive": "30m"` (Ollama) or `"-1"` for always. llama-server keeps it loaded.
- **The start of the prompt is kept.** The driver puts what does not change first (the place, the actions, the instructions, the examples) and the values last. llama-server and Ollama keep the work on the start of the last prompt, so the next question only reads the changed end.
- **Fewer sources and actions.** Each is a line in every prompt.
- **A smaller model** for questions only (`"commands": {"enable": false}`).

## Measure it

`tools/eval.py` (installed in `/usr/share/vscpl2drv-llm/tools/`) sends a list of questions, commands and rule wishes to a running driver, checks what the driver did with each (the actions sent, the rule made, or only an answer), and deletes the rules it made:

```bash
python3 tools/eval.py --url http://127.0.0.1:8095 --repeat 2
```

```text
Model qwen2.5-3b (openai), 11 cases x 2
PASS  86.6 s  What is the temperature outside?
PASS  22.5 s  Is the front door open?
PASS  20.5 s  Turn on the hall light
PASS  27.0 s  Dim the living room lights to 30 percent
...
PASS  48.8 s  If the garage gets colder than 3 degrees, start the garage heater
PASS  39.1 s  When it gets dark, turn on the porch light
...
22 of 22 passed (100 %), median 34.9 s per answer
```

A failed case says what the driver did, and why it refused the model's answer:

```text
FAIL  11.5 s  Turn off the hall light when the front door closes, but only on weekdays
            did ['hall light off'], should do nothing now
            no rule was made
```

`tools/eval-cases.json` fits the home example. Write cases for your own configuration, with the words you and the others in the house use:

```json
[
  { "text": "Is the front door open?", "answer": true },
  { "text": "Turn on the hall light", "actions": [ "hall light on" ] },
  { "text": "Start the garage heater", "pending": [ "garage heater on" ] },
  { "text": "If the garage gets colder than 3 degrees, start the garage heater",
    "rule": { "source": "garage temperature", "below": 3, "then": [ "garage heater on" ] } }
]
```

Run it against `vscpl2drv-llm-try` with your configuration (the made-up events do not matter for most cases), not against the daemon: it sends the actions.
