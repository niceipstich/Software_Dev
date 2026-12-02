# nice_front

Reads RTL, asks a model to group each module's ports into interfaces, checks the answer against the exact RTL facts
and the policy, and writes `design.json` and `design.tcl`.

## Run (from this folder)

    pip install -r requirements.txt
    python -m nice_front                                        # built-in sample, fake model
    python -m nice_front my.sv other.sv --top my_top --fake     # your RTL, fake model
    python -m nice_front my.sv other.sv --top my_top --model qwen3   # your RTL, real Ollama model
    python -m nice_front my.sv --top my_top --model qwen3 --policy-dir ./my_policy --trace

Output goes to `out/` (change with `--out`). Items a person should look at are listed as `review:` lines
and in the `review` list inside `design.json`. With `--trace`, `trace.json` lists every tool call the agent made, per module.

## RAG and agent features

- **Policy knowledge base:** the `.md` files in `nice_front/policy/`. Each blank-line separated paragraph is a passage with an id
  such as `handshake#0`. Add your own with `--policy-dir`; a file with the same name as a built-in topic replaces it.
- **`search_policy`:** BM25 search over those passages (pure Python, no embeddings). Groups cite the passage ids they rely on
  in `sources`; `save_record` rejects ids that do not exist.
- **`find_similar_modules`:** shows how earlier modules with similar port names were grouped in the same run.
  Only verified groups with confidence at or above `--threshold` are remembered, and nothing is saved between runs.
- **`get_interface_candidates`:** deterministic hints: prefix groups, role guesses, clock/reset ports, warnings.
- **Repeat guard:** an identical repeated tool call gets a "result unchanged, call save_record" note.
- `design.json` records `policy_sha` (fingerprint of the policy text) and `prompt_version`.

## Which file does what

| File | Job | Uses the model? |
|---|---|---|
| `cli.py` | command line, runs the steps, writes the files | no |
| `rtl_index.py` | exact facts from the RTL (modules, ports, widths, instances, wiring) via pyslang | no |
| `records.py` | the record types the model must answer with | no |
| `prompts.py` | the system prompt and `PROMPT_VERSION` | - |
| `policy/*.md` | the built-in policy knowledge base, one topic per file | - |
| `policy_index.py` | loads the policy files and searches them (BM25) | no |
| `tools.py` | the tools the model may call, and the state they read | called by the model |
| `verify.py` | plain-code checks of the model's answer (ports, names, citations) | no |
| `finish_tool.py` | `save_record`: validates the answer and ends the agent loop | called by the model |
| `agent_local.py` | the agent loop: ask model, run tools, repeat guard, trace | yes |
| `interface_agent.py` | groups the ports of ONE module using the pieces above | yes |
| `fake_model.py` | rule-based stand-in for the model, for testing | no |
| `connects.py` | exact connections between instances in the top module | no |
| `orchestrator.py` | runs the agent on every module leaves-first, builds the records dict and review list | yes |
| `emit_json.py` | writes `design.json` and `trace.json` | no |
| `emit_tcl.py` | writes `design.tcl` in the manual style | no |
| `sample.py` | built-in sample RTL | no |
| `__main__.py` | makes `python -m nice_front` work | no |

## Data flow

    policy/*.md -> policy_index (search) ---------------------.
    RTL files -> rtl_index (facts) -> orchestrator            |
                                        |- interface_agent (per module: model + tools + verify) -> groups
                                        |- connects (exact)
                                        -> records dict -> emit_json -> design.json (+ trace.json)
                                                         -> emit_tcl  -> design.tcl
