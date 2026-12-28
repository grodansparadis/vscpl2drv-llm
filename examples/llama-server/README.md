# llama-server

[llama.cpp](https://github.com/ggml-org/llama.cpp)'s `llama-server` runs a model from a GGUF file, without anything else installed, and serves the OpenAI-style API. It is a good choice on a small computer, a Raspberry Pi, or when you want to choose the exact model file.

Build it (or take a release from the llama.cpp releases page):

```bash
git clone https://github.com/ggml-org/llama.cpp
cmake -S llama.cpp -B llama.cpp/build -DCMAKE_BUILD_TYPE=Release
cmake --build llama.cpp/build --target llama-server -j4
```

Get a model in GGUF form. Qwen2.5 3B Instruct, Q4_K_M (2 GB):

```bash
curl -LO https://huggingface.co/Qwen/Qwen2.5-3B-Instruct-GGUF/resolve/main/qwen2.5-3b-instruct-q4_k_m.gguf
```

Run it:

```bash
llama.cpp/build/bin/llama-server -m qwen2.5-3b-instruct-q4_k_m.gguf \
    -c 8192 --host 127.0.0.1 --port 8080 --alias qwen2.5-3b -t 4
```

| Option | What |
| --- | --- |
| `-c 8192` | The context. The prompt of the home example is about 1100 tokens; each source and action adds 15 to 40, and a conversation adds its turns |
| `--alias` | The name the driver gives in `llm.model` |
| `-t 4` | CPU threads. The number of real cores, or one fewer to leave the daemon room |
| `--host 127.0.0.1` | Only this computer. Do not open it to the network without a reason |

The `llm` part of the driver's configuration:

```json
"llm": { "api": "openai", "url": "http://127.0.0.1:8080", "model": "qwen2.5-3b", "timeout": 300 }
```

llama-server keeps the start of the last prompt. The driver puts what does not change (the place, the actions, the instructions, the examples) first and the values last, so only the end of the prompt is read again for each question: the second question is much faster than the first.

A systemd unit to run it as a service is in `llama-server.service`.
