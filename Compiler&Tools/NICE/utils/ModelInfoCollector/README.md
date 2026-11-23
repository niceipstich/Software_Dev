# nice_front: code files for the agentic RTL front-end

One small file per job. Every code line has a comment. Section numbers refer to the document
"NICE: Agentic AI RTL Front-End (RTL to JSON or Tcl)".

## Which model is used

- Default: `qwen3` through Ollama, set in `nice_front/config.toml` (`[model] name`). This is the tag used in the
  Ollama tool-calling documentation. Any Ollama model that supports tool calling can replace it.
- Hosted or private model: set `mode = "sdk"`; `agent_sdk.py` then uses the Claude Agent SDK.
- No model is hard-coded in any Python file. The tests use fake models, so they need no model.

## Files and what each does

| File | Job | Spec section |
| --- | --- | --- |
| `config.toml`, `config.py` | Settings and the code that loads them | 14 |
| `rtl_index.py` | Reads RTL with pyslang: modules, ports, instances, port maps. No model | 7 |
| `tools.py` | The read-only tools the agent can call | 7 |
| `records.py` | The typed answer the agent returns | 8 |
| `verify.py` | Plain-code checks on an answer | 11 |
| `finish_tool.py` | The tool that ends an agent run, with validation | 8 |
| `prompts.py` | The system prompt text | 14 |
| `agent_local.py` | The agent loop for a local model (Ollama) | 8 |
| `agent_sdk.py` | The same agent on the Claude Agent SDK | 8 |
| `interface_agent.py` | The Interface agent: picks the runner and runs one module | 6 |
| `connects.py` | Exact connects from port maps, plain code | 10 |
| `orchestrator.py` | Bottom-up order, cache, review list, records | 5, 9 |
| `emit_json.py`, `emit_tcl.py`, `templates/design.tcl.j2` | Write design.json and design.tcl | 10 |
| `cli.py` | The command line | 14 |
| `fake_model.py` | Fake models for tests | 15 |
| `tests/test_flow.py` | Offline tests for the whole flow | 15 |

## Install

    python3 -m venv .venv && . .venv/bin/activate
    pip install -r requirements.txt

## Run

    # local model: install Ollama, then pull the model named in config.toml
    ollama pull qwen3
    python -m nice_front.cli rtl_samples/top.sv rtl_samples/mod2.sv --top top --out out

If Ollama is not running, the run still finishes: every module is listed in `design.json` under `review`,
with the reason, and its ports are left ungrouped.

## Test (no model needed)

    python -m pytest -q tests

## What is not done yet

- Naming agent and Connect agent. Connects are derived by plain code from port maps (`connects.py`);
  slices, expressions and wrapper logic are skipped and need the Connect agent.
- Interface ports and modports are skipped in `rtl_index.py`.
- Two instances of one module with different parameters share one entry.
- The Tcl spelling in `templates/design.tcl.j2` is an illustration. Replace it with the exact NICE syntax.
- Not run against a real model: the loop follows the Ollama documentation and was tested with fake models.
  `agent_sdk.py` was imported but not run, because it needs credentials.
- Pin versions after you pick them (pyslang 12.2.0, ollama 0.6.3, pydantic 2.13.5, jinja2 3.1.6,
  networkx 3.7, typer 0.29.2 were the versions used here).
