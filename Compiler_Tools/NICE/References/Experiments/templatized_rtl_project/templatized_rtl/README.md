# Templatized RTL: adder-tree project

Parameterized adder trees, with constraint checking, back-pressure, a parameter-aware
scoreboard and a formal sweep. Companion to the written explanation.

## Files

| File | What it is |
|---|---|
| `param_pkg.sv` | Constant helper functions (`is_pow2`, `clog_r`, `ipow`, `balanced_reg_at`, ...). Safe to call from parameter expressions, always terminate. |
| `sum_tree_pipe.sv` | Radix-2 pipelined tree. `PIPE_STAGES` = latency, `PLACE` = `"BALANCED"` or `"OUTPUT"` (leave registers to retiming). |
| `sum_tree_radix.sv` | Same, with `RADIX` 2..16 (fewer, wider levels). |
| `hs_stage.sv` | One elastic (valid/ready) pipeline register. |
| `sum_tree_hs.sv` | Radix-2 tree with valid/ready back-pressure, built from `hs_stage`. |
| `sum_golden.sv` | Behavioural reference: plain sum plus an S-cycle delay line. |
| `sb_pkg.sv` | Parameterized in-order scoreboard class (`T`, `MAX_OUTSTANDING`), plain SV. |
| `sum_uvm_pkg.sv` | The same checks as parameterized UVM classes. **Not compiled** (see below). |
| `tb_sum_tree.sv`, `tb_sum_tree_hs.sv`, `tb_wrappers.sv` | Self-checking testbenches, single-config tops, and an all-in-one-simulation sweep top. |
| `formal_top.sv`, `formal_hs.sv` | Formal wrappers: tree vs golden model; tagged-item back-pressure check. |
| `elab_check.py` | Elaboration sweep: legal configs must elaborate, illegal ones must fail with the module's own message. |
| `formal_sweep.py` | Formal sweep with Yosys, including mutation tests that must fail. |
| `sweep.py` | Simulator sweep (Verilator 5) with pairwise config selection. **Not run** (see below). |

## Run

```
pip install pyslang yowasp-yosys allpairspy
python3 elab_check.py          # about a minute, needs no simulator
python3 formal_sweep.py        # about two minutes (--quick: about 20 s)
python3 sweep.py               # needs Verilator 5
```

## What has actually been run, and what has not

Run and passing:

* `elab_check.py`: 155 legal configurations elaborate; 9 illegal ones are rejected with the
  expected `$fatal` message; all testbench tops elaborate (slang front end).
* `formal_sweep.py` (Yosys + slang):
  * 110 tree configurations (radix 2/3/4/10, both placements, N from 1 to 17, stages from 0
    to 5) are **proven for unbounded depth** by temporal induction against the golden model.
  * 96 back-pressure configurations pass a bounded (depth 12) tagged-item check.
  * 5 mutants are refuted: golden latency off by one (3 configs), and an always-ready
    `hs_stage` that drops items under stalls (2 tags).

Not run:

* **No simulation was performed.** No simulator was available. The testbenches
  (`tb_*.sv`, `sb_pkg.sv`) and `sweep.py` are elaborated and type-checked but never
  executed. The formal runs cover the same behaviour for the configurations listed, but
  the testbenches themselves are unproven.
* `sum_uvm_pkg.sv` was not compiled (no UVM library). Expect small API fixes.
* No SymbiYosys flow is included. The Yosys `sat` flow here uses zero-initialised state;
  a SymbiYosys port needs an explicit reset assumption in the first cycle.

## Scope of the formal results

* Tree proofs hold for the parameter values in the grid, not for every N/W. Larger values
  need simulation or a larger grid.
* The back-pressure check tracks tagged items 0..2 over 12 steps with random stalls and a
  source that holds valid/data until accepted (built into `formal_hs.sv`). It is
  bounded, not an unbounded proof.
* The golden model and the tree share the same reset convention (valid bits reset, data
  bits not). A change to that convention needs both updated.

## Tool notes learned along the way

* The YoWASP build of Yosys cannot start threads (use `read_slang -j 1`) and only sees the
  working directory.
* That front end does not implement an elaboration `$info` when it fires; `$fatal`, `$error`
  and `$warning` worked. `$info` was removed from `sum_tree_hs.sv` for that reason.
* String parameters are awkward on tool command lines, so the formal wrappers take placement
  as a bit (`PLACE_OUTPUT`).
* `sat -prove-asserts` imports `assume` conditions as proof obligations here, so the source
  protocol rule is built into `formal_hs.sv` structurally instead of being assumed.
