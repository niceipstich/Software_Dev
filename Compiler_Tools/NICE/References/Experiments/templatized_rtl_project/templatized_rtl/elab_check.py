#!/usr/bin/env python3
"""Elaboration-time sweep of the templatized RTL using slang (pyslang).

  pip install pyslang
  python3 elab_check.py

For every LEGAL configuration the design must elaborate with no errors.
For every ILLEGAL configuration elaboration must FAIL with the module's own
message (this is the "negative test" for each $fatal constraint).

No simulator is needed: this exercises generate expansion, constant functions,
width/type checking and the elaboration-time $fatal/$error checks.
"""
import itertools
import subprocess
import sys

RTL = ["param_pkg.sv", "hs_stage.sv", "sum_tree_pipe.sv", "sum_tree_radix.sv", "sum_tree_hs.sv"]
TBF = RTL + ["sb_pkg.sv", "tb_sum_tree.sv", "tb_sum_tree_hs.sv", "tb_wrappers.sv"]


def _worker(argline: str) -> int:
    import pyslang
    d = pyslang.driver.Driver()
    d.addStandardArgs()
    if not d.parseCommandLine("slang " + argline):
        return 2
    if not d.processOptions() or not d.parseAllSources():
        return 2
    c = d.createCompilation()
    d.reportCompilation(c, False)
    return 0 if d.diagEngine.numErrors == 0 else 1


def run(top, files, params):
    args = [f"--top {top}"] + [f"-G {k}={v}" for k, v in params.items()] + files
    p = subprocess.run([sys.executable, "-I", __file__, "--worker", " ".join(args)],
                       capture_output=True, text=True)
    return p.returncode, p.stdout + p.stderr


def legal_configs():
    # (module, parameter dict)
    cfgs = []
    # radix-2 trees: N around powers of two, narrow/wide W, stages below/at/above L, both placements
    for n, w, s, pl in itertools.product([1, 2, 3, 8, 13, 17], [1, 8, 33], [0, 1, 2, 7], ["BALANCED", "OUTPUT"]):
        cfgs.append(("sum_tree_pipe", dict(N=n, W=w, PIPE_STAGES=s, PLACE=f"\\\"{pl}\\\"")))
    for n, w, s in [(1, 8, 0), (5, 4, 2), (16, 8, 4), (13, 8, 9)]:
        cfgs.append(("sum_tree_hs", dict(N=n, W=w, PIPE_STAGES=s)))
    for n, w, r, s in [(1, 8, 2, 0), (4, 8, 4, 1), (17, 8, 4, 2), (64, 16, 4, 3), (27, 8, 3, 3), (100, 8, 10, 2), (9, 8, 16, 0)]:
        cfgs.append(("sum_tree_radix", dict(N=n, W=w, RADIX=r, PIPE_STAGES=s)))
    return cfgs


def illegal_configs():
    # (module, parameter dict, substring expected in the output)
    return [
        ("sum_tree_pipe",  dict(N=0),                              "sum_tree_pipe: N=0 must be >= 1"),
        ("sum_tree_pipe",  dict(W=0),                              "sum_tree_pipe: W=0 must be >= 1"),
        ("sum_tree_pipe",  dict(PIPE_STAGES=-1),                   "PIPE_STAGES=-1 must be >= 0"),
        ("sum_tree_pipe",  dict(PLACE="\\\"MIDDLE\\\""),           "must be BALANCED or OUTPUT"),
        ("sum_tree_hs",    dict(PIPE_STAGES=-3),                   "sum_tree_hs: PIPE_STAGES=-3"),
        ("sum_tree_radix", dict(RADIX=1),                          "RADIX=1 must be in 2..16"),
        ("sum_tree_radix", dict(RADIX=17),                         "RADIX=17 must be in 2..16"),
        ("sum_tree_radix", dict(N=0),                              "sum_tree_radix: N=0 must be >= 1"),
        ("sum_tree_radix", dict(PLACE="\\\"X\\\""),                "must be BALANCED or OUTPUT"),
    ]


def main():
    fails = 0
    legal = legal_configs()
    for top, params in legal:
        rc, out = run(top, RTL, params)
        errs = [l for l in out.splitlines() if "error" in l.lower()]
        status = "ok" if rc == 0 else "FAIL"
        if rc != 0:
            fails += 1
            print(f"[{status}] legal {top} {params}\n  " + "\n  ".join(errs[:4]))
    print(f"legal configs: {len(legal) - fails}/{len(legal)} elaborate cleanly")

    neg_fail = 0
    ill = illegal_configs()
    for top, params, needle in ill:
        rc, out = run(top, RTL, params)
        good = (rc != 0) and (needle in out)
        if not good:
            neg_fail += 1
            print(f"[FAIL] illegal {top} {params}: rc={rc}, expected message not found: {needle!r}")
            print("  " + "\n  ".join(out.splitlines()[:6]))
    print(f"illegal configs: {len(ill) - neg_fail}/{len(ill)} rejected with the expected message")

    # Testbench tops must elaborate too (checks classes, scoreboard, wrappers, sweep generate).
    tb_fail = 0
    tbs = [("tb_single", {}), ("tb_single", dict(TREE=1, RADIX=4, N=17)),
           ("tb_single_hs", {}), ("tb_single_hs", dict(PIPE_STAGES=0, N=1)), ("tb_sweep", {})]
    for top, params in tbs:
        rc, out = run(top, TBF, params)
        if rc != 0:
            tb_fail += 1
            print(f"[FAIL] testbench {top} {params}\n  " + "\n  ".join(out.splitlines()[:6]))
    print(f"testbench tops: {len(tbs) - tb_fail}/{len(tbs)} elaborate cleanly")
    return 1 if (fails or neg_fail or tb_fail) else 0


if __name__ == "__main__":
    if len(sys.argv) >= 3 and sys.argv[1] == "--worker":
        sys.exit(_worker(sys.argv[2]))
    sys.exit(main())
