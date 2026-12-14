"""nice_front - groups RTL ports into interfaces with a model and writes design.json and design.tcl.

Run from the folder that contains this package:
    python -m nice_front                                    (built-in sample, fake model)
    python -m nice_front my.sv other.sv --top my_top --fake (your RTL, fake model)
    python -m nice_front my.sv other.sv --top my_top --model qwen3   (your RTL, real Ollama model)
"""  # package marker
