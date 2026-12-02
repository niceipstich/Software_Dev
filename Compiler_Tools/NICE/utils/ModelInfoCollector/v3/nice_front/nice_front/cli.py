"""cli.py - the command line: reads the options, runs the pipeline, writes design.json and design.tcl."""  # what this file holds
import argparse  # reads the command line
import json  # prints review items
import sys  # exit codes and the error stream
from pathlib import Path  # path handling

from . import tools  # set_index() and set_policy() give the tools the design and the policy
from .emit_json import write_json  # design.json and trace.json writer
from .emit_tcl import render_tcl  # design.tcl text
from .fake_model import rule_chat  # stand-in model, no Ollama needed
from .orchestrator import build_records  # runs all modules
from .policy_index import PolicyIndex, load_policy  # the policy knowledge base
from .rtl_index import Index  # exact RTL facts
from .sample import write_sample  # built-in sample RTL


def write_files(records, out, traces=None):  # save design.json and design.tcl (and trace.json when asked)
    out.mkdir(parents=True, exist_ok=True)  # create the output folder
    tcl = render_tcl(records)  # first, so writer problems land in records["review"]
    write_json(records, out / "design.json")  # the JSON file
    (out / "design.tcl").write_text(tcl)  # the Tcl file
    if traces is not None:  # --trace was given
        write_json(traces, out / "trace.json")  # what the agent did, per module


def main():  # entry point
    ap = argparse.ArgumentParser(prog="nice_front", description="Group RTL ports into interfaces and write design.json / design.tcl")  # command line parser
    ap.add_argument("files", nargs="*", help="RTL files; none = built-in sample")  # RTL files
    ap.add_argument("--top", default=None, help="top module name")  # optional top
    ap.add_argument("--model", default="qwen3", help="Ollama model tag")  # model name
    ap.add_argument("--fake", action="store_true", help="use the built-in fake model, no Ollama")  # test switch
    ap.add_argument("--temperature", type=float, default=0.0)  # 0 = most repeatable
    ap.add_argument("--max-turns", type=int, default=15)  # model calls per module
    ap.add_argument("--threshold", type=float, default=0.8)  # review threshold
    ap.add_argument("--policy-dir", default=None, help="folder of .md policy files (one topic per file) added to the built-in policy")  # your own knowledge base
    ap.add_argument("--trace", action="store_true", help="also write trace.json: every tool call the agent made, per module")  # audit trail
    ap.add_argument("--out", default="out", help="output folder")  # where the files go
    args = ap.parse_args()  # read the command line
    files = [Path(f) for f in args.files]  # RTL paths
    if not files:  # nothing given: use the built-in sample
        folder, files, args.top = write_sample()  # sample files, top = "top"
        args.fake = True  # the sample uses the fake model
        print(f"no files given: using built-in sample RTL in {folder} with the fake model")  # tell the user
    if args.fake:  # fake model chosen
        chat_fn, args.model = rule_chat, "fake-rule-model"  # no Ollama needed
    else:  # real local model
        from ollama import chat as chat_fn  # imported only when needed
    try:  # input problems get a short message
        tools.set_policy(PolicyIndex(load_policy(args.policy_dir)))  # built-in policy plus your files
        index = Index(files, args.top)  # elaborate the RTL
    except (RuntimeError, OSError) as e:  # RTL errors, unknown top, unreadable file, missing policy folder
        print(f"error: {e}", file=sys.stderr)  # one-line message
        sys.exit(2)  # exit code 2 = bad input
    tools.set_index(index)  # let the tools see this design
    traces = {}  # filled while the agents run
    records = build_records(index, args, chat_fn, traces)  # run all modules
    write_files(records, Path(args.out), traces if args.trace else None)  # write design.json, design.tcl and maybe trace.json
    print(f"wrote {args.out}/design.json and {args.out}/design.tcl; {len(records['review'])} item(s) need review")  # result
    for item in records["review"]:  # show each review item
        print("  review:", json.dumps(item, sort_keys=True))  # one line each
    print((Path(args.out) / "design.tcl").read_text())  # show the Tcl
