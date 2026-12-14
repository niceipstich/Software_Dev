#!/usr/bin/env python3
# ==============================================================================================
# nice_front.py  -  NICE v3 FRONT-END
#                   RTL (SystemVerilog files)  ->  facts  ->  records  ->  design.json + design.tcl
# ==============================================================================================
#
# READ THIS FIRST - WHAT THIS FILE DOES, IN PLAIN WORDS
#   NICE (the C++ kernel) needs an input file that lists modules, ports, interfaces, instances and
#   connections. People normally write that by hand. This file builds it FROM THE RTL instead:
#     1. It parses the RTL with pyslang (a SystemVerilog compiler library).      -> FACTS
#     2. It groups related ports into interfaces (s_tdata, s_tvalid, s_tready -> interface "s").
#     3. It gives every port a tool name:  <interface>_<declared name>.            -> RECORDS
#     4. It checks the records with ten plain-code checks (the "verifier").
#     5. It writes the files NICE reads: design.json and design.tcl (+ audit and review lists).
#
# AI CONCEPTS - WHERE THEY ARE AND WHERE THEY ARE NOT   (you asked me to state these)
#   HONEST STATEMENT: this file does NOT call any LLM and does NOT contain an AI agent. It is the
#   deterministic (plain code) part of an AI-first design. It is built so that agents can plug in
#   safely. Every place that uses or prepares for an AI idea is tagged in the comments with [AI: ...].
#   The ideas are:
#     [AI: Agentic AI]        An "agent" is an LLM that uses tools to do a job. In the v3 design the
#                             Interface agent (groups ports) and Naming agent (names ports) would call
#                             the tool functions in this file (get_instances, get_portmap, resolve_net).
#                             Here, simple rules do the agents' job instead. --groups is the plug-in point.
#     [AI: Tool use]          Agents do not read RTL. They call small read-only functions that return
#                             facts. Those functions are in section 5 (the hierarchy tools).
#     [AI: Propose-verify]    The agent PROPOSES, plain code VERIFIES, a person APPROVES. The ten checks
#                             (section 9) are the "verify" step. They trust nothing an agent says.
#     [AI: Human in the loop] Doubtful items (inout, struct, low confidence) go to a review list for a
#                             person instead of being guessed (section 7 and 8).
#     [AI: Seeding]           Rule-based groups are written into the facts file so an agent starts from
#                             a good first guess instead of from nothing.
#     [AI: Privacy by design] Facts, not source code, leave the tool. Mode C hides names (section 10).
#     [AI: Guardrails]        Output scan, 200-row page cap, 1 MB cap, no network call, audit summary.
#     [AI: Evidence]          Level 2 paths give an agent (and the verifier) proof, not just names.
#
# WHAT WAS ADDED  (the 7 front-end changes from the v3 Release Notes)
#   [1] Hierarchy tools in the SAME file as the port extractor, so ONE parse feeds both:
#         get_instances()  every instance with path, module and depth
#         get_portmap()    for one instance: each port, direction, widths and the net on it
#         resolve_net()    for one net in one parent: every driver and load
#   [2] Naming rule: tool name = <interface>_<declared name> (for example s_tdata), made by ONE
#         function (tool_name) and enforced by verifier check 9.
#   [3] Level 2 paths: comb/seq paths from input ports to output ports of each module, used as extra
#         evidence for verifier check 4 (a ready<->valid comb path inside one group is flagged).
#   [4] inout, struct, array, ref and interface ports go to the REVIEW list instead of being emitted;
#         they are counted in the audit ("review_counts") for the pilot.
#   [5] Two schemas: "nice-extract/1" = input facts (written first), "nice-front/1" = output records.
#         Rule-based groups are stored as "groups_seed"; --groups replaces them with an agent's proposal.
#   [6] Mode A (local) is the default. Mode C redacts names using an allow-list and keeps a local
#         rename.json; --rename-in reuses an earlier map; --restore maps names back.
#   [7] A pyslang version and API check runs first (check_api) and stops with a clear message.
#   ALSO: the ten verifier checks are those in the "Verification and human review" table of the
#         Agentic RTL Front-End spec, plus an output scan, an audit summary and the X_ error codes.
#
# LIMITS (be aware)
#   - No LLM is called. Rules make the records. An agent can plug in through --groups.
#   - Slices are not tracked: a connection to a part-select or concatenation goes to review.
#   - design.tcl covers the TOP level only; deeper levels are in design.json.
#   - The Tcl spelling follows the NICE input spec table; the spec marks parts "Assumed"/"Open".
#     Module-level ad hoc "port" lines are an assumption. Change TCL_TEMPLATE if syntax changes.
#   - Tested only with pyslang 12.2.0 on a small example.
#
# USAGE
#   python3 nice_front.py a.sv b.sv --top top --out out_dir [--mode A|B|C]
#                         [--groups groups.json] [--rename-in rename.json]
#   python3 nice_front.py --restore out_dir/design.json --rename-in out_dir/rename.json
# ==============================================================================================

# ---------------------------------------------------------------------------------------------
# SECTION 1 - IMPORTS (standard library only, apart from pyslang and optional jinja2)
# ---------------------------------------------------------------------------------------------
import argparse  # reads the options typed on the command line
import hashlib  # makes a SHA-256 fingerprint of the RTL files
import json  # reads and writes the JSON files
import os  # checks files exist and makes the output folder
import re  # regular expressions, used for the Tcl name rule
import sys  # gives us the exit code and the error stream
from collections import defaultdict  # a dictionary that creates missing entries by itself

# ---------------------------------------------------------------------------------------------
# SECTION 2 - CONSTANTS (settings that are easy to find and change)
# ---------------------------------------------------------------------------------------------
TOOL_VERSION = "0.1"  # version text printed into the generated files
TESTED_PYSLANG = {"12.2.0"}  # pyslang versions this file has actually been run with
SCHEMA_EXTRACT = "nice-extract/1"  # name of the input-facts file format [5]
SCHEMA_FRONT = "nice-front/1"  # name of the output-records file format [5]
MAX_ROWS = 200  # a tool returns at most this many rows (keeps an agent's context small) [AI: Guardrails]
MAX_BYTES = 1_000_000  # nice_extract.json must stay below 1 MB [AI: Guardrails]
CONF_LIMIT = 0.8  # a group with confidence below this goes to a person for review [AI: Human in the loop]
TCL_WORD = re.compile(r"^[A-Za-z_][A-Za-z0-9_]*$")  # a name that Tcl can read without quoting
PROTOCOLS = {  # known interface "families": the role words (port-name endings) each one uses
    "axi_stream": {"tdata", "tvalid", "tready", "tlast", "tkeep", "tuser", "tid", "tdest", "tstrb"},  # AXI-Stream roles
    "apb": {"psel", "penable", "pwrite", "paddr", "pwdata", "prdata", "pready", "pslverr", "pstrb", "pprot"},  # APB roles
    "handshake": {"data", "valid", "ready", "last", "keep", "user", "id", "dest"},  # plain valid/ready roles
}  # end of the protocol table
BACK_ROLES = {"ready", "tready", "pready"}  # "ready"-type roles flow backwards, against the data
VALID_ROLES = {"valid", "tvalid", "psel"}  # "valid"-type roles flow forwards, with the data
ALLOW = {"clk", "rst", "n", "data", "valid", "ready", "in", "out", "m", "s", "addr", "wdata",  # words that may stay real in mode C
         "rdata", "sel", "en", "enable", "write", "read", "last", "keep", "user", "id",  # more allowed words
         "dest", "strb", "top", "u", "tdata", "tvalid", "tready", "tlast", "tkeep", "tuser",  # more allowed words
         "tid", "tdest", "tstrb", "psel", "penable", "pwrite", "paddr", "pwdata", "prdata",  # more allowed words
         "pready", "pslverr", "pstrb", "pprot", "misc"}  # the allow-list ends here [AI: Privacy by design]
NAME_KEYS = {"name", "module", "port", "net", "from", "to", "path", "top", "tool_name",  # JSON keys whose values are design names
             "interface", "declared", "rtl", "ports", "instance", "parent", "id", "driver",  # more name keys
             "loads", "members_ports", "target", "ids", "review_ports", "nets"}  # more name keys; redaction and the scan look only here
DIRS = {"In": "input", "Out": "output", "InOut": "inout", "Ref": "ref"}  # translates pyslang direction words to NICE words


class FrontError(Exception):  # one error type for every expected failure
    def __init__(self, code, msg):  # an error carries a short code and a message
        super().__init__(f"{code}: {msg}")  # the printed text shows both
        self.code = code  # keep the code (X_SYNTAX, X_UNKNOWN_MODULE, ...) for the audit


# ---------------------------------------------------------------------------------------------
# SECTION 3 - [7] PYSLANG VERSION AND API CHECK
#   Why: pyslang changes between releases (12.2.0 hides classes the older API had at top level).
#   Failing early with a clear message is better than a confusing crash half-way through.
# ---------------------------------------------------------------------------------------------
def check_api():  # first thing main() calls
    try:  # pyslang may not be installed
        import pyslang as ps  # load the SystemVerilog parser library
    except ImportError as exc:  # it is missing
        raise FrontError("X_SYNTAX", "pyslang is not installed: pip install pyslang") from exc  # stop with a hint
    need = [  # every dotted name this file calls later
        "syntax.SyntaxTree.fromFiles", "ast.Compilation", "ast.SymbolKind", "ast.ArgumentDirection",  # parsing and symbols
        "ast.ExpressionKind", "ast.InstanceSymbol", "ast.PortSymbol", "ast.ProceduralBlockSymbol",  # expressions, instances, ports, always-blocks
        "ast.ProceduralBlockKind", "ast.AssignmentExpression",  # always-block kinds and assignments
    ]  # end of the list
    missing = []  # names that this pyslang version does not have
    for dotted in need:  # test each name in turn
        obj = ps  # begin at the top of the library
        for part in dotted.split("."):  # follow the dots one step at a time
            obj = getattr(obj, part, None)  # look up the next step, None if absent
            if obj is None:  # not found
                missing.append(dotted)  # remember what is missing
                break  # no need to test the rest of this name
    if missing:  # the installed pyslang is too different
        raise FrontError("X_SYNTAX", f"pyslang {getattr(ps, '__version__', '?')} lacks: {missing}")  # stop clearly
    version = str(getattr(ps, "__version__", "unknown"))  # the installed version as text
    note = None if version in TESTED_PYSLANG else f"pyslang {version} was not tested; tested: {sorted(TESTED_PYSLANG)}"  # warn if untested
    return ps, version, note  # give back the library, its version and an optional warning


# ---------------------------------------------------------------------------------------------
# SECTION 4 - PARSE AND ELABORATE (ONE parse feeds ports AND hierarchy) [1]
# ---------------------------------------------------------------------------------------------
def compile_design(ps, files, top):  # read the RTL and build the design tree
    for f in files:  # every file must exist before we start
        if not os.path.isfile(f):  # a path that is not a file
            raise FrontError("X_SYNTAX", f"file not found: {f}")  # stop with a clear message
    tree = ps.syntax.SyntaxTree.fromFiles(list(files))  # parse all files together as one design
    comp = ps.ast.Compilation()  # an empty compilation (the "elaborated design" container)
    comp.addSyntaxTree(tree)  # put the parsed files into it
    errors = []  # compiler errors we will report (not hide)
    for diag in comp.getAllDiagnostics():  # every message the compiler produced
        if diag.isError():  # warnings are ignored, errors are kept
            text = str(diag.code)  # the error name, for example DiagCode(UnknownModule)
            code = "X_UNKNOWN_MODULE" if "UnknownModule" in text else "X_SYNTAX"  # translate to our own error code
            errors.append({"code": code, "diag": text})  # keep it for the audit file
    tops = list(comp.getRoot().topInstances)  # the modules nobody instantiates
    if not tops:  # nothing to analyse
        raise FrontError("X_SYNTAX", "no top module found")  # stop
    chosen = [t for t in tops if top is None or t.name == top]  # take the requested top, or all if none was named
    if not chosen:  # the requested name does not exist
        raise FrontError("X_UNKNOWN_MODULE", f"top '{top}' not found; tops are {[t.name for t in tops]}")  # stop, list the choices
    return comp, chosen[0], errors  # the design, its top instance and the errors


def sha256_files(files):  # fingerprint of the RTL, so a reader can tell which RTL made a file
    h = hashlib.sha256()  # start the fingerprint
    for f in sorted(files):  # sorted so the same files always give the same hash
        with open(f, "rb") as fh:  # open the file as raw bytes
            h.update(fh.read())  # feed it into the hash
    return h.hexdigest()  # return the fingerprint as text


# ---------------------------------------------------------------------------------------------
# SECTION 5a - LEVEL 0: PORT FACTS (the plain extractor's job)
# ---------------------------------------------------------------------------------------------
def port_fact(ps, port):  # describe one port of a module
    kind = str(port.kind).split(".")[-1]  # what sort of port: Port, MultiPort or InterfacePort
    fact = {"name": port.name, "dir": None, "width": None, "type": "scalar", "review": None}  # start with empty facts
    if kind == "InterfacePort":  # a SystemVerilog "interface" port
        fact["type"] = "interface"  # label it
        fact["review"] = "X_PORT_TYPE"  # not supported: a person must look [4]
        return fact  # such a port has no direction or width to read
    if kind == "MultiPort":  # one port built from several pieces
        fact["type"] = "multi"  # label it
        fact["review"] = "X_PORT_TYPE"  # not supported: a person must look [4]
        return fact  # stop here
    fact["dir"] = DIRS.get(str(port.direction).split(".")[-1], "?")  # input / output / inout / ref
    ptype = port.type  # the data type of the port
    if ptype.isError:  # the compiler could not resolve the type
        fact["review"] = "X_WIDTH_UNRESOLVED"  # report that the width is unknown
        fact["type"] = "error"  # label it
        return fact  # stop here
    fact["width"] = int(ptype.bitWidth)  # total number of bits
    if ptype.isStruct or ptype.isUnpackedStruct:  # a struct port
        fact["type"] = "struct"  # label it
        fact["review"] = "X_PORT_TYPE"  # send to review instead of guessing [4]
    elif ptype.isUnpackedArray:  # an array port
        fact["type"] = "array"  # label it
        fact["review"] = "X_PORT_ARRAY"  # send to review [4]
    if fact["dir"] == "inout":  # the NICE kernel rejects inout
        fact["review"] = fact["review"] or "X_PORT_TYPE"  # review (keep an earlier reason if there is one)
        fact["type"] = fact["type"] if fact["type"] != "scalar" else "inout"  # label it
    if fact["dir"] == "ref":  # ref ports are not supported
        fact["review"] = fact["review"] or "X_PORT_TYPE"  # review
    return fact  # the finished facts for this port


# ---------------------------------------------------------------------------------------------
# SECTION 5b - LEVEL 2: COMB / SEQ PATHS FROM INPUT PORTS TO OUTPUT PORTS [3]
#   Why: names can lie, wiring cannot. Paths are EVIDENCE for an agent and for verifier check 4.
#   [AI: Evidence]
# ---------------------------------------------------------------------------------------------
def names_under(ps, node):  # list every signal name found below one syntax node
    out = []  # names, in the order seen (repeats allowed)

    def cb(n):  # slang calls this for every node in the subtree
        if type(n).__name__ == "NamedValueExpression":  # a node that mentions a signal
            out.append(n.symbol.name)  # keep the signal name
    node.visit(cb)  # walk the whole subtree
    return out  # the collected names


def module_edges(ps, body):  # find "target depends on source" links inside one module
    edges = []  # triples (target, source, is_sequential)
    for member in body:  # look at everything declared in the module
        kind = str(member.kind).split(".")[-1]  # the member's kind as text
        if kind not in ("ProceduralBlock", "ContinuousAssign"):  # only always-blocks and "assign" hold logic
            continue  # ignore declarations, ports and instances
        is_seq = False  # becomes True if a clock edge controls this block
        if kind == "ProceduralBlock":  # an always / always_ff / always_comb block
            pk = str(member.procedureKind).split(".")[-1]  # which kind of always block
            is_seq = pk == "AlwaysFF"  # always_ff is clocked, so sequential
        clocks, lhs, allnames = set(), [], []  # clock names, written names, every name seen
        edge_seen = [False]  # a flag the callback can change: did we see @(posedge ...)?

        def cb(n, clocks=clocks, lhs=lhs, allnames=allnames, edge_seen=edge_seen):  # called for each node in the block
            tn = type(n).__name__  # the node's class name
            if tn == "SignalEventControl":  # the @(posedge clk) part
                clocks.update(names_under(ps, n.expr))  # these signals are clocks, not data
                edge_seen[0] = True  # a clock edge exists, so the block is sequential
            if tn == "AssignmentExpression":  # x = y or x <= y
                lhs.extend(names_under(ps, n.left))  # the names on the left are being written
            if tn == "NamedValueExpression":  # any signal mention
                allnames.append(n.symbol.name)  # count it
        member.visit(cb)  # walk the block
        seq = is_seq or edge_seen[0]  # sequential if always_ff or if a clock edge was seen
        written = set(lhs)  # the signals this block writes
        count_all, count_lhs = defaultdict(int), defaultdict(int)  # how often each name appears overall / on a left side
        for nme in allnames:  # count every mention
            count_all[nme] += 1  # one more
        for nme in lhs:  # count every write
            count_lhs[nme] += 1  # one more
        reads = {nme for nme in count_all if count_all[nme] > count_lhs[nme] and nme not in clocks}  # names that are also read, minus clocks
        for tgt in written:  # every written signal ...
            for src in reads:  # ... depends on every signal read in the block (a safe over-estimate)
                edges.append((tgt, src, seq))  # record the link
    return edges  # all links of this module


def module_paths(ps, body, ports):  # turn the links into input-port -> output-port paths
    edges = module_edges(ps, body)  # the raw links
    graph = defaultdict(list)  # source -> list of (target, is_sequential)
    for tgt, src, seq in edges:  # build the graph
        graph[src].append((tgt, seq))  # one arrow
    ins = [p["name"] for p in ports if p["dir"] == "input"]  # the module's input ports
    outs = {p["name"] for p in ports if p["dir"] == "output"}  # the module's output ports
    paths = []  # the answer rows
    for start in ins:  # follow arrows from every input
        seen = {}  # node -> True if every way to reach it passes a register
        todo = [(start, False)]  # a stack of (node, passed_a_register)
        while todo:  # until nothing is left to visit
            node, seq = todo.pop()  # take one
            if node in seen and (seen[node] or not seq):  # already known with an equal or better answer
                continue  # skip it
            seen[node] = seq if node not in seen else (seen[node] and seq)  # keep "comb" if any comb way exists
            for nxt, eseq in graph.get(node, []):  # follow each outgoing arrow
                todo.append((nxt, seq or eseq))  # once a register is passed, the path is "seq"
        for dest, seq in seen.items():  # everything we reached
            if dest in outs and dest != start:  # we reached an output port
                paths.append({"from": start, "to": dest, "kind": "seq" if seq else "comb"})  # one path row
    paths.sort(key=lambda r: (r["from"], r["to"]))  # fixed order so two runs match
    return paths  # all input -> output paths


# ---------------------------------------------------------------------------------------------
# SECTION 5c - MODULE FACTS, CACHED PER MODULE (dedup: two copies of mod2 are read once)
# ---------------------------------------------------------------------------------------------
def module_facts(ps, inst, cache, want_paths=True):  # ports and paths of the module behind one instance
    mod = inst.definition.name  # the module's name
    if mod in cache:  # already analysed through another instance
        return cache[mod]  # reuse it (saves work, and an agent would save tokens)
    ports = [port_fact(ps, p) for p in inst.body.portList]  # Level 0: facts for every port
    paths = module_paths(ps, inst.body, ports) if want_paths else []  # Level 2: paths
    cache[mod] = {"name": mod, "ports": ports, "paths": paths}  # remember the result
    return cache[mod]  # hand it back


# ---------------------------------------------------------------------------------------------
# SECTION 5d - [1] HIERARCHY TOOLS: get_instances, get_portmap, resolve_net
#   [AI: Tool use] These are the read-only tools an agent would call. They return FACTS only
#   (names, widths, nets) and never RTL text, so no source code needs to reach a model.
# ---------------------------------------------------------------------------------------------
def get_instances(ps, top, page=0):  # tool 1: list the instances, one page at a time
    rows, review = [], []  # instance rows and things for a person to check

    def walk(inst, path, parent, depth):  # visit one instance, then its children
        rows.append({"path": path, "name": inst.name, "module": inst.definition.name,
                     "parent": parent, "depth": depth})  # one row per instance
        for m in inst.body:  # look through what the module contains
            kind = str(m.kind).split(".")[-1]  # kind as text
            if kind == "InstanceArray":  # an array of instances
                review.append({"id": f"{path}.{m.name}", "code": "X_PORT_ARRAY", "reason": "instance array"})  # not supported: review
            elif kind == "Instance":  # an ordinary instance
                walk(m, f"{path}.{m.name}", path, depth + 1)  # go one level deeper
    walk(top, top.name, None, 0)  # start at the top module
    start = page * MAX_ROWS  # first row of the requested page
    return rows[start:start + MAX_ROWS], review, len(rows)  # one page, review items, total count


def net_of(ps, expr):  # tool helper: what is attached to one port?
    if expr is None:  # the port is left open
        return {"net": None, "form": "unconnected", "width": None}  # nothing connected
    if str(expr.kind).split(".")[-1] == "Assignment":  # outputs are wrapped in an assignment
        expr = expr.left  # the real net is on the left side
    kind = str(expr.kind).split(".")[-1]  # what kind of expression it is
    width = int(expr.type.bitWidth) if not expr.type.isError else None  # width on the net side
    if kind == "NamedValue":  # simply a net name
        return {"net": expr.symbol.name, "form": "net", "width": width}  # the easy case
    return {"net": None, "form": "expr", "width": width, "nets": sorted(set(names_under(ps, expr)))}  # select, concat, ...: review


def get_portmap(ps, inst):  # tool 2: the port map of one instance
    rows = []  # one row per port
    for pc in inst.portConnections:  # every port connection of the instance
        port = pc.port  # the port being connected
        fact = port_fact(ps, port)  # its direction and width
        info = net_of(ps, pc.expression)  # what it is connected to
        rows.append({"port": port.name, "dir": fact["dir"], "width": fact["width"],
                     "net": info["net"], "form": info["form"], "net_width": info["width"],  # net name, shape, net-side width
                     "review": fact["review"]})  # carry the review flag along
    return rows[:MAX_ROWS]  # cap the rows like every tool [AI: Guardrails]


def hierarchy(ps, top, cache):  # walk the whole design once and collect instances and port maps
    insts, maps = [], {}  # instance rows and port maps by path
    review = []  # items for a person
    stack = [(top, top.name, None, 0)]  # to-do list: (instance, path, parent path, depth)
    while stack:  # until every instance is visited
        inst, path, parent, depth = stack.pop()  # take the next one
        module_facts(ps, inst, cache)  # make sure its module is analysed (once per module)
        insts.append({"path": path, "name": inst.name, "module": inst.definition.name,
                      "parent": parent, "depth": depth})  # one instance row
        if parent is not None:  # the top module has no parent, so no port map
            maps[path] = get_portmap(ps, inst)  # its port map
        for m in inst.body:  # children of this instance
            kind = str(m.kind).split(".")[-1]  # kind as text
            if kind == "InstanceArray":  # not supported
                review.append({"id": f"{path}.{m.name}", "code": "X_PORT_ARRAY", "reason": "instance array"})  # send to review
            elif kind == "Instance":  # a normal child
                stack.append((m, f"{path}.{m.name}", path, depth + 1))  # visit it later
    insts.sort(key=lambda r: (-r["depth"], r["path"]))  # deepest first = "bottom-up levels", like the orchestrator
    return insts, maps, review  # everything the later steps need


def resolve_net(insts, maps, cache, parent_path, net):  # tool 3: who drives and who loads one net
    drivers, loads = [], []  # the two answer lists
    pmod = next(r["module"] for r in insts if r["path"] == parent_path)  # the module that owns the net
    for p in cache[pmod]["ports"]:  # the owner's own ports
        if p["name"] == net:  # a port with the same name as the net
            if p["dir"] not in ("input", "output"):  # inout/ref are neither driver nor load here
                continue  # they are in the review list already
            (drivers if p["dir"] == "input" else loads).append(  # an input port drives the net inside; an output port loads it
                {"end": f"{parent_path}.{p['name']}", "boundary": True, "width": p["width"], "review": p["review"]})  # the end point
    for r in insts:  # every instance
        if r["parent"] != parent_path:  # only children of this parent
            continue  # skip the others
        for pm in maps.get(r["path"], []):  # each port of the child
            if pm["net"] == net:  # this port is on our net
                ep = {"end": f"{r['path']}.{pm['port']}", "boundary": False, "width": pm["width"], "review": pm["review"],
                      "net_width": pm["net_width"]}  # the end point
                if pm["dir"] == "output":  # a child output drives the net
                    drivers.append(ep)  # driver
                elif pm["dir"] == "input":  # a child input loads the net
                    loads.append(ep)  # load
    return {"net": net, "parent": parent_path, "drivers": drivers, "loads": loads}  # the answer


# ---------------------------------------------------------------------------------------------
# SECTION 6 - [5] RULE-BASED GROUPS (the "seed") AND [2] THE NAMING RULE
#   [AI: Agentic AI] In v3 the Interface agent proposes these groups and the Naming agent names them.
#   Here rules do it, and the result is stored as "groups_seed" so an agent can start from it.
# ---------------------------------------------------------------------------------------------
def split_name(name):  # cut "s_tdata" into prefix "s" and role "tdata"
    if "_" not in name:  # nothing to cut
        return None, name  # no prefix
    prefix, role = name.rsplit("_", 1)  # cut at the LAST underscore
    return prefix, role.lower()  # the prefix and the lower-case role


def seed_groups(ports):  # guess interface groups for one module from port names
    by_prefix = defaultdict(list)  # prefix -> list of (port, role)
    for p in ports:  # every port
        if p["review"]:  # review ports are never grouped
            continue  # skip it
        prefix, role = split_name(p["name"])  # cut the name
        if prefix:  # needs a prefix to be groupable
            by_prefix[prefix].append((p, role))  # file it under its prefix
    groups = []  # the answer
    for prefix in sorted(by_prefix):  # sorted so output is stable
        members = by_prefix[prefix]  # ports sharing this prefix
        roles = {r for _, r in members}  # their role words
        best, hit = None, 0  # best protocol and how many roles matched
        for proto, table in PROTOCOLS.items():  # compare with each known protocol
            n = len(roles & table)  # number of matching roles
            if n > hit:  # a better match than before
                best, hit = proto, n  # keep it
        has_pair = bool(roles & VALID_ROLES) and bool(roles & BACK_ROLES)  # both a valid and a ready present
        if hit >= 2 and has_pair:  # looks like a real handshake interface
            conf = 0.95  # high confidence
        elif hit >= 2:  # known words but no valid/ready pair
            conf = 0.7  # low confidence: below CONF_LIMIT, so a person reviews it [AI: Human in the loop]
        else:  # not recognised
            continue  # make no group
        groups.append({"name": prefix, "protocol": best, "confidence": conf,
                       "source": "rules", "ports": sorted(p["name"] for p, _ in members)})  # one proposed group
    return groups  # all proposed groups


def tool_name(interface, declared):  # [2] THE ONE PLACE that builds a tool name
    return f"{interface}_{declared}"  # <interface>_<declared name>, for example ifce1_a


def apply_naming(ports, groups):  # attach group, declared name and tool name to each port
    owner = {}  # port name -> list of (group, declared name)
    for g in groups:  # each group
        for pn in g["ports"]:  # each member port
            declared = pn[len(g["name"]) + 1:] if pn.startswith(g["name"] + "_") else pn  # drop the "<group>_" start
            owner.setdefault(pn, []).append((g["name"], declared))  # a list, so duplicates stay visible to the verifier
    out = []  # ports with names added
    for p in ports:  # each port
        o = owner.get(p["name"], [])  # its group(s), if any
        q = dict(p)  # copy so the original facts stay unchanged
        if o:  # the port is in a group
            q["group"], q["declared"] = o[0]  # use the first group
            q["tool_name"] = tool_name(o[0][0], o[0][1])  # <interface>_<declared>
        else:  # an ad hoc port keeps its RTL name
            q["group"], q["declared"], q["tool_name"] = None, p["name"], p["name"]  # no interface
        out.append(q)  # keep it
    return out  # the named ports


# ---------------------------------------------------------------------------------------------
# SECTION 7 - BUILD THE FACTS FILE (nice-extract/1)
# ---------------------------------------------------------------------------------------------
def build_extract(ps, files, top, mode, groups_override):  # run the analysis once and gather the facts
    comp, topinst, errors = compile_design(ps, files, top)  # ONE parse and elaboration [1]
    cache = {}  # per-module facts, shared by all instances of a module
    insts, maps, hreview = hierarchy(ps, topinst, cache)  # hierarchy from the same parse [1]
    modules = []  # module records for the file
    review = list(hreview)  # the review list starts with hierarchy problems
    for name in sorted(cache):  # modules in a fixed order
        m = cache[name]  # this module's facts
        seeds = seed_groups(m["ports"])  # rule-based groups [5]
        chosen = groups_override.get(name, seeds)  # an agent's proposal replaces the seeds [AI: Agentic AI plug-in]
        ports = apply_naming(m["ports"], chosen)  # add tool names [2]
        for p in ports:  # collect review items from ports [4]
            if p["review"]:  # inout / struct / array / ref / interface
                review.append({"id": f"{name}.{p['name']}", "code": p["review"], "reason": p["type"]})  # one item
        for g in chosen:  # collect review items from groups
            if g["confidence"] < CONF_LIMIT:  # not sure enough
                review.append({"id": f"{name}.{g['name']}", "code": "LOW_CONFIDENCE", "reason": f"{g['confidence']}"})  # a person checks it
        modules.append({"name": name, "ports": ports, "paths": m["paths"][:MAX_ROWS], "groups_seed": seeds,
                        "groups": chosen})  # the module record (seed and chosen groups both kept)
    extract = {"schema": SCHEMA_EXTRACT, "tool": f"nice_front {TOOL_VERSION}", "top": topinst.name, "mode": mode,  # header fields
               "input_hash": sha256_files(files), "errors": errors, "modules": modules,  # hash, compiler errors and modules
               "instances": insts, "portmaps": maps, "review": review}  # hierarchy, port maps and review list
    return extract  # the facts file content


# ---------------------------------------------------------------------------------------------
# SECTION 8 - BUILD THE RECORDS FILE (nice-front/1): connections, then modules
# ---------------------------------------------------------------------------------------------
def build_connections(extract):  # turn port maps into driver -> load connections
    mods = {m["name"]: m for m in extract["modules"]}  # modules by name
    cache = {n: {"ports": m["ports"]} for n, m in mods.items()}  # the shape resolve_net expects
    insts, maps = extract["instances"], extract["portmaps"]  # hierarchy data
    conns, review = [], []  # connections and review items
    nets = sorted({(r["parent"], pm["net"]) for r in insts if r["parent"] for pm in maps.get(r["path"], []) if pm["net"]})  # every (parent, net) pair
    for parent, net in nets:  # handle each net
        res = resolve_net(insts, maps, cache, parent, net)  # who drives it, who loads it
        for d in res["drivers"]:  # each driver
            for l in res["loads"]:  # each load
                if d["review"] or l["review"]:  # one end is a review port [4]
                    review.append({"id": f"{d['end']}->{l['end']}", "code": "SKIPPED_CONNECT", "reason": "review port"})  # note it
                    continue  # do not emit it
                conns.append({"from": d["end"], "to": l["end"], "net": net, "parent": parent,
                              "width_from": d["width"], "width_to": l["width"],  # port widths at both ends
                              "net_width_from": d.get("net_width", d["width"]), "net_width_to": l.get("net_width", l["width"]),  # net-side widths
                              "boundary": d["boundary"] or l["boundary"]})  # True when one end is the parent's own port
        if res["loads"] and not res["drivers"]:  # something listens but nothing drives
            for l in res["loads"]:  # each load
                review.append({"id": f"{parent}.{net}->{l['end']}", "code": "UNDRIVEN_NET", "reason": "no driver in RTL"})  # flag it
        if len(res["drivers"]) > 1:  # more than one driver on one net
            review.append({"id": f"{parent}.{net}", "code": "E_MULTI_DRIVER", "reason": f"{len(res['drivers'])} drivers"})  # flag it
    for r in insts:  # complex connections are not emitted
        for pm in maps.get(r["path"], []):  # each port
            if pm["form"] == "expr":  # a part-select, concatenation, ...
                review.append({"id": f"{r['path']}.{pm['port']}", "code": "X_PATH_UNKNOWN", "reason": "complex expression"})  # a person checks it
    conns.sort(key=lambda c: (c["from"], c["to"]))  # fixed order
    return conns, review  # connections and review items


def build_front(extract):  # make the final records from the facts
    conns, creview = build_connections(extract)  # connections
    modules = []  # module records
    for m in extract["modules"]:  # each module
        emitted = [p for p in m["ports"] if not p["review"]]  # [4] review ports are NOT emitted
        ifaces = []  # interface records
        for g in m["groups"]:  # each group
            members = [p for p in emitted if p["group"] == g["name"]]  # its emitted member ports
            ifaces.append({"name": g["name"], "protocol": g["protocol"], "confidence": g["confidence"], "source": g["source"],  # group header
                           "members": [{"declared": p["declared"], "port": p["name"], "tool_name": p["tool_name"],  # member names
                                        "dir": p["dir"], "width": p["width"]} for p in members]})  # member direction and width
        adhoc = [{"declared": p["declared"], "port": p["name"], "tool_name": p["tool_name"], "dir": p["dir"], "width": p["width"]}
                 for p in emitted if p["group"] is None]  # ports that belong to no interface
        modules.append({"name": m["name"], "interfaces": ifaces, "adhoc_ports": adhoc,
                        "review_ports": [p["name"] for p in m["ports"] if p["review"]]})  # the module record
    tn = {}  # (module, port) -> tool name
    for m in extract["modules"]:  # build the lookup
        for p in m["ports"]:  # each port
            tn[(m["name"], p["name"])] = p["tool_name"]  # store it
    mod_of = {r["path"]: r["module"] for r in extract["instances"]}  # instance path -> module name
    insts = [{"path": r["path"], "name": r["name"], "module": r["module"], "parent": r["parent"]}
             for r in sorted(extract["instances"], key=lambda r: r["path"]) if r["parent"]]  # instances except the top
    for c in conns:  # write each connection end with the TOOL name
        for side in ("from", "to"):  # driver end and load end
            inst, port = c[side].rsplit(".", 1)  # split "top.u_a.m_tdata" into instance and port
            c[side + "_tool"] = c[side][:-len(port)] + tn.get((mod_of.get(inst), port), port)  # instance path + tool name
    front = {"schema": SCHEMA_FRONT, "tool": f"nice_front {TOOL_VERSION}", "top": extract["top"], "mode": extract["mode"],  # header
             "input_hash": extract["input_hash"], "modules": modules, "instances": insts, "connections": conns,  # content
             "review": extract["review"] + creview}  # everything a person should look at
    return front  # the records


# ---------------------------------------------------------------------------------------------
# SECTION 9 - THE TEN VERIFIER CHECKS  (table in the Agentic RTL Front-End spec)
#   [AI: Propose-verify] Plain code, written apart from any agent, trusting nothing an agent says.
#   Even if an agent proposes a bad group, a check below fails and nothing is emitted.
# ---------------------------------------------------------------------------------------------
def verify(front, extract, fresh):  # returns one result per check
    res = []  # the results

    def add(num, title, bad):  # store the outcome of one check
        res.append({"check": num, "title": title, "ok": not bad, "detail": bad[:10]})  # pass when the problem list is empty
    emitted = {f"{m['name']}.{p['port']}" for m in front["modules"] for i in m["interfaces"] for p in i["members"]}  # ports in interfaces
    emitted |= {f"{m['name']}.{p['port']}" for m in front["modules"] for p in m["adhoc_ports"]}  # plus ad hoc ports
    reviewed = {f"{m['name']}.{p}" for m in front["modules"] for p in m["review_ports"]}  # ports sent to review
    truth = {f"{m['name']}.{p['name']}" for m in fresh["modules"] for p in m["ports"]}  # ports according to a second, fresh elaboration
    add(1, "Every port is accounted for", sorted((truth ^ (emitted | reviewed))))  # emitted + reviewed must equal the parser's list
    ftruth = {(m["name"], p["name"]): p for m in fresh["modules"] for p in m["ports"]}  # fresh facts per port
    bad2 = []  # direction or width mismatches
    for m in front["modules"]:  # each module
        members = [p for i in m["interfaces"] for p in i["members"]] + m["adhoc_ports"]  # emitted ports
        for p in members:  # each one
            t = ftruth.get((m["name"], p["port"]))  # what the parser says
            if not t or t["dir"] != p["dir"] or t["width"] != p["width"]:  # direction/width must match exactly
                bad2.append(f"{m['name']}.{p['port']}")  # report it
    add(2, "Direction and width are exact", bad2)  # check 2
    seen, bad3 = {}, []  # port -> group, and the duplicates
    for m in front["modules"]:  # each module
        for i in m["interfaces"]:  # each interface
            for p in i["members"]:  # each member
                key = f"{m['name']}.{p['port']}"  # the port id
                if key in seen:  # already in another group
                    bad3.append(key)  # duplicate
                seen[key] = i["name"]  # remember it
    for m in extract["modules"]:  # also look at the raw group lists, where an agent may list a port twice
        count = defaultdict(int)  # appearances per port
        for g in m["groups"]:  # each group
            for pn in g["ports"]:  # each port in it
                count[pn] += 1  # one more
        bad3 += [f"{m['name']}.{k}" for k, v in count.items() if v > 1]  # more than once = duplicate
    add(3, "One interface per port", sorted(set(bad3)))  # check 3
    bad4, evidence = [], []  # role problems, and Level 2 evidence notes
    for m in extract["modules"]:  # each module
        pdir = {p["name"]: p for p in m["ports"]}  # ports by name
        comb = {(r["from"], r["to"]) for r in m["paths"] if r["kind"] == "comb"}  # combinational paths [3]
        for g in m["groups"]:  # each group
            roles = defaultdict(list)  # role word -> ports
            for pn in g["ports"]:  # each member
                if pn not in pdir:  # the group names a port that does not exist
                    bad4.append(f"{m['name']}.{g['name']}: unknown port {pn}")  # an agent may invent names; catch it
                    continue  # next port
                roles[split_name(pn)[1]].append(pdir[pn])  # file by role
            for role, ps_ in roles.items():  # each role
                if len(ps_) > 1:  # for example two "ready" outputs
                    bad4.append(f"{m['name']}.{g['name']}: two ports with role {role}")  # report it
            vdirs = {p["dir"] for r in VALID_ROLES for p in roles.get(r, [])}  # directions of valid-type ports
            rdirs = {p["dir"] for r in BACK_ROLES for p in roles.get(r, [])}  # directions of ready-type ports
            if vdirs and rdirs and vdirs == rdirs:  # valid and ready must flow opposite ways
                bad4.append(f"{m['name']}.{g['name']}: valid and ready have the same direction")  # report it
            for r in BACK_ROLES:  # evidence from Level 2: is ready wired straight to valid?
                for rp in roles.get(r, []):  # each ready port
                    for v in VALID_ROLES:  # each valid role
                        for vp in roles.get(v, []):  # each valid port
                            if (rp["name"], vp["name"]) in comb or (vp["name"], rp["name"]) in comb:  # combinational link
                                evidence.append(f"{m['name']}.{g['name']}: comb path between {rp['name']} and {vp['name']}")  # advisory note
    add(4, "Interface is internally consistent", bad4)  # check 4
    res[-1]["evidence"] = evidence[:10]  # [3] attach the Level 2 evidence (advisory, does not fail the check)
    bad5, bad6, bad7 = [], [], []  # lists for checks 5, 6 and 7
    pmaps = fresh["portmaps"]  # port maps from the fresh elaboration
    for c in front["connections"]:  # each connection
        for side in ("from", "to"):  # both ends
            inst, port = c[side].rsplit(".", 1)  # instance path and port name
            if c["boundary"] and inst == c["parent"]:  # this end is the parent's own port
                continue  # check 1 already covers its existence
            if not any(pm["port"] == port and pm["net"] == c["net"] for pm in pmaps.get(inst, [])):  # not in the RTL port map
                bad5.append(f"{c['from']}->{c['to']}")  # report it
        fd = c["from"].rsplit(".", 1)  # driver end as [instance, port]
        ld = c["to"].rsplit(".", 1)  # load end as [instance, port]
        for end, want in ((fd, "output"), (ld, "input")):  # a driver must be an output, a load an input
            if c["boundary"] and end[0] == c["parent"]:  # the parent's own port has the opposite sense
                want = "input" if end is fd else "output"  # parent input drives, parent output loads
            pm = next((x for x in pmaps.get(end[0], []) if x["port"] == end[1]), None)  # the port-map row
            if pm and pm["dir"] != want:  # wrong direction
                bad6.append(f"{c['from']}->{c['to']}")  # report it
            if not pm and not (c["boundary"] and end[0] == c["parent"]):  # no row and not a boundary port
                bad6.append(f"{c['from']}->{c['to']}")  # report it
        ws = {c["width_from"], c["width_to"], c["net_width_from"], c["net_width_to"]} - {None}  # all widths seen on this connection
        if len(ws) > 1:  # they must all agree
            bad7.append(f"{c['from']}->{c['to']} widths {c['width_from']}/{c['net_width_from']} vs {c['width_to']}/{c['net_width_to']}")  # report it
    add(5, "Every connect exists in the RTL", sorted(set(bad5)))  # check 5
    add(6, "Drivers are outputs and loads are inputs", sorted(set(bad6)))  # check 6
    add(7, "Slice widths agree", bad7)  # check 7 (net level; part-selects go to review)
    rtl_loads = set()  # inputs the RTL connects to a plain net
    review_ids = {r["id"] for r in front["review"]}  # ids already sent to review
    for path, rows in pmaps.items():  # each instance's port map
        for pm in rows:  # each port
            if pm["dir"] == "input" and pm["net"] and not pm["review"]:  # a plainly connected input
                rtl_loads.add(f"{path}.{pm['port']}")  # the RTL says it is driven
    front_loads = {c["to"] for c in front["connections"]}  # inputs that our records drive
    skipped = {r["id"].split("->")[-1] for r in front["review"] if r["code"] in ("SKIPPED_CONNECT", "UNDRIVEN_NET")}  # loads sent to review
    add(8, "No input left undriven that the RTL drives", sorted(rtl_loads - front_loads - skipped - review_ids))  # check 8
    bad9, word = [], TCL_WORD  # name problems and the Tcl rule
    for m in front["modules"]:  # each module
        names = defaultdict(int)  # tool names seen, to find duplicates
        for i in m["interfaces"]:  # each interface
            for p in i["members"]:  # each member
                if p["tool_name"] != tool_name(i["name"], p["declared"]):  # [2] the naming rule is enforced here
                    bad9.append(f"{m['name']}.{p['port']}: tool name {p['tool_name']} is not <interface>_<declared>")  # report it
                names[p["tool_name"]] += 1  # count it
                if not word.match(p["tool_name"]) or not word.match(p["port"]):  # must be a legal Tcl word
                    bad9.append(f"{m['name']}.{p['port']}: illegal name")  # report it
        for p in m["adhoc_ports"]:  # ad hoc ports
            names[p["tool_name"]] += 1  # count it
            if not word.match(p["tool_name"]):  # must be a legal Tcl word
                bad9.append(f"{m['name']}.{p['port']}: illegal name")  # report it
        bad9 += [f"{m['name']}: duplicate tool name {k}" for k, v in names.items() if v > 1]  # names must be unique per module
    add(9, "Names are legal (and follow <interface>_<declared>)", bad9)  # check 9
    counts_f = (len(front["modules"]), sum(len(m["review_ports"]) + len(m["adhoc_ports"]) + sum(len(i["members"]) for i in m["interfaces"]) for m in front["modules"]),
                len(front["instances"]) + 1)  # modules, ports, instances (top included) in our records
    counts_p = (len(fresh["modules"]), sum(len(m["ports"]) for m in fresh["modules"]), len(fresh["instances"]))  # the same counts from the parser
    add(10, "Completeness at the end", [] if counts_f == counts_p else [f"records {counts_f} vs parser {counts_p}"])  # check 10
    return res  # all ten results


# ---------------------------------------------------------------------------------------------
# SECTION 10 - [6] REDACTION (mode C), rename.json AND RESTORE
#   [AI: Privacy by design] When a hosted model is used (mode C), names that could reveal the design
#   are swapped for tokens before leaving; the map stays on your machine; names are restored afterwards.
# ---------------------------------------------------------------------------------------------
class Redactor:  # swaps real words for tokens and back
    def __init__(self, enabled, prior=None):  # create it
        self.enabled = enabled  # True only in mode C
        self.fwd = dict(prior or {})  # real word -> token (loaded from an earlier rename.json if given)
        self.n = len(self.fwd)  # how many tokens exist, so new ones get new numbers

    def word(self, w):  # translate one word (no underscores inside)
        if not self.enabled or w.lower() in ALLOW or w.isdigit() or w == "":  # allowed words stay as they are
            return w  # unchanged
        if w not in self.fwd:  # a new word
            self.n += 1  # next number
            self.fwd[w] = f"x{self.n:03d}"  # a token such as x007
        return self.fwd[w]  # the token

    def name(self, s):  # translate a full name such as top.u_a.s_tdata
        return ".".join("_".join(self.word(t) for t in comp.split("_")) for comp in s.split("."))  # dots, then underscores, word by word

    def restore(self, s):  # translate tokens back to real words
        inv = {v: k for k, v in self.fwd.items()}  # the reverse map
        return ".".join("_".join(inv.get(t, t) for t in comp.split("_")) for comp in s.split("."))  # word by word


def walk_names(obj, fn, key=None):  # apply fn to every name-valued string in a JSON-like tree
    if isinstance(obj, dict):  # an object
        if key == "portmaps":  # this dict is keyed by instance path, so the KEYS are names too
            return {fn(k): walk_names(v, fn, k) for k, v in obj.items()}  # rename the keys as well
        return {k: walk_names(v, fn, k) for k, v in obj.items()}  # otherwise keep keys, recurse into values
    if isinstance(obj, list):  # a list
        return [walk_names(v, fn, key) for v in obj]  # every item inherits the key
    if isinstance(obj, str) and key in NAME_KEYS or (isinstance(obj, str) and key and key.endswith("_tool")):  # a string in a name field
        return fn(obj)  # transform it
    return obj  # numbers, flags and other text stay as they are


def output_scan(tree, allowed):  # [AI: Guardrails] last look: every name in the output must be one a tool returned
    bad = []  # strings that are not on the allowed list

    def look(o, key=None):  # recursive walk
        if isinstance(o, dict):  # an object
            for k, v in o.items():  # each member
                look(v, k)  # go inside
        elif isinstance(o, list):  # a list
            for v in o:  # each item
                look(v, key)  # go inside
        elif isinstance(o, str) and (key in NAME_KEYS or (key and key.endswith("_tool"))):  # a name field
            for part in o.replace("->", ".").split("."):  # a dotted path is checked part by part
                if part and part not in allowed:  # unknown name: something leaked or was invented
                    bad.append(f"{key}={o}")  # report it
    look(tree)  # start at the top
    return sorted(set(bad))  # unique, sorted


# ---------------------------------------------------------------------------------------------
# SECTION 11 - EMIT: JSON FILES AND THE TCL FILE
#   The Tcl text comes from a Jinja2 TEMPLATE, so a syntax change edits one text block, not code.
#   The language model (if any) never prints these files: code does, so the two files cannot disagree.
# ---------------------------------------------------------------------------------------------
TCL_TEMPLATE = """\
# generated by nice_front {{ version }}; input sha256:{{ input_hash }}; do not edit
{% for m in modules %}module {{ m.name|w }} {
{% for i in m.interfaces %}    Interface {{ i.name|w }} {
{% for p in i.members %}        port {{ p.declared|w }} -direction {{ p.dir }} -width {{ p.width }} -rtl {{ p.port|w }}
{% endfor %}    }
{% endfor %}{% for p in m.adhoc_ports %}    port {{ p.tool_name|w }} -direction {{ p.dir }} -width {{ p.width }}
{% endfor %}{% for r in m.review_ports %}    # REVIEW: port {{ r|w }} not emitted (inout, struct, array, ref or interface)
{% endfor %}}
{% endfor %}Design {
{% for i in instances %}    instance {{ i.module|w }} {{ i.name|w }}
{% endfor %}{% if nested %}    # NOT EMITTED: {{ nested }} deeper-level instances/connects (see design.json); Tcl covers the top level only
{% endif %}    connectivity {
{% for c in connections %}{% if c.boundary %}        # boundary: {{ c.from_tool }} -> {{ c.to_tool }} (net {{ c.net }})
{% else %}        connect {{ c.from_tool|w }} {{ c.to_tool|w }} -net
{% endif %}{% endfor %}    }
}
"""  # the template ends here; all Tcl spelling lives in this one block


def tcl_word(s):  # the ONE function that quotes a name for Tcl
    if TCL_WORD.match(s) or re.fullmatch(r"[A-Za-z_][A-Za-z0-9_.]*", s):  # a plain word or an inst.port path
        return s  # no quoting needed
    if s.count("{") != s.count("}") or "\\" in s:  # cannot be quoted safely
        raise FrontError("X_SYNTAX", f"name cannot be quoted for Tcl: {s}")  # stop
    return "{" + s + "}"  # braces quote the name


def render_tcl(front):  # build the text of design.tcl from the records
    try:  # Jinja2 is the template engine named in the spec
        import jinja2  # load it only here so a missing package gives a clear note
    except ImportError:  # not installed
        return None  # the caller prints a note
    env = jinja2.Environment(undefined=jinja2.StrictUndefined, keep_trailing_newline=True)  # strict: a typo in the template is an error
    env.filters["w"] = tcl_word  # the template calls tcl_word as the "w" filter
    mods = sorted(front["modules"], key=lambda m: m["name"])  # fixed order: modules by name
    for m in mods:  # sort inside each module too
        m["interfaces"] = sorted(m["interfaces"], key=lambda i: i["name"])  # interfaces by name
        for i in m["interfaces"]:  # each interface
            i["members"] = sorted(i["members"], key=lambda p: p["declared"])  # members by declared name
        m["adhoc_ports"] = sorted(m["adhoc_ports"], key=lambda p: p["tool_name"])  # ad hoc ports by name
        m["review_ports"] = sorted(m["review_ports"])  # review ports by name
    top, pre = front["top"], front["top"] + "."  # connects in the Design scope are written relative to the top
    kids = sorted((i for i in front["instances"] if i["parent"] == top), key=lambda i: i["path"])  # top-level instances only
    rel = []  # connects of the top scope, with the "top." prefix removed
    for c in front["connections"]:  # each connection
        if c["parent"] == top:  # only the top scope is emitted
            d = dict(c)  # copy it
            d["from_tool"] = c["from_tool"][len(pre):] if c["from_tool"].startswith(pre) else c["from_tool"]  # relative driver
            d["to_tool"] = c["to_tool"][len(pre):] if c["to_tool"].startswith(pre) else c["to_tool"]  # relative load
            rel.append(d)  # keep it
    nested = (len(front["instances"]) - len(kids)) + sum(1 for c in front["connections"] if c["parent"] != top)  # what is left out
    return env.from_string(TCL_TEMPLATE).render(version=TOOL_VERSION, input_hash=front["input_hash"], modules=mods,
                                                instances=kids, connections=rel, nested=nested)  # the finished text


def write_json(path, obj):  # write JSON the same way every time
    with open(path, "w", encoding="utf-8") as fh:  # open the output file
        json.dump(obj, fh, indent=2, sort_keys=True)  # sorted keys: two runs give identical bytes
        fh.write("\n")  # end the file with a newline


def counts_for_audit(front):  # [4] how many review items of each kind (used to size the pilot)
    rc = defaultdict(int)  # code -> count
    for r in front["review"]:  # each review item
        rc[r["code"]] += 1  # count it
    return dict(sorted(rc.items()))  # sorted for stable output


# ---------------------------------------------------------------------------------------------
# SECTION 12 - MAIN: read options, run every step in order, write files, print a summary
# ---------------------------------------------------------------------------------------------
def main(argv=None):  # the program's entry point
    ap = argparse.ArgumentParser(description="NICE v3 front-end: RTL -> nice-extract/1 -> nice-front/1 + design.tcl")  # option reader
    ap.add_argument("files", nargs="*", help="SystemVerilog files")  # the RTL files
    ap.add_argument("--top", default=None, help="top module name")  # which module is the top
    ap.add_argument("--out", default="nice_out", help="output folder")  # where to write
    ap.add_argument("--mode", default="A", choices=["A", "B", "C"], help="A local (default), B private cloud, C hosted+redacted")  # [6]
    ap.add_argument("--groups", default=None, help="JSON {module: [{name, ports, protocol, confidence}]} proposed by an agent")  # [5] agent plug-in
    ap.add_argument("--rename-in", default=None, help="rename.json from an earlier run")  # [6] reuse a name map
    ap.add_argument("--restore", default=None, help="map a redacted JSON back using --rename-in")  # [6] undo redaction
    a = ap.parse_args(argv)  # read the command line
    try:  # every expected failure is a FrontError with an X_ code
        prior = json.load(open(a.rename_in)) if a.rename_in else None  # earlier name map, if any
        red = Redactor(a.mode == "C", prior)  # redaction is on only in mode C
        if a.restore:  # restore mode needs no RTL
            if not prior:  # it needs the map
                raise FrontError("X_SYNTAX", "--restore needs --rename-in")  # stop
            tree = json.load(open(a.restore))  # the redacted file
            out = walk_names(tree, red.restore)  # put real names back
            dest = os.path.splitext(a.restore)[0] + ".restored.json"  # name of the result
            write_json(dest, out)  # write it
            print(f"restored -> {dest}")  # tell the user
            return 0  # done
        if not a.files:  # normal mode needs RTL files
            raise FrontError("X_SYNTAX", "no RTL files given")  # stop
        ps, version, note = check_api()  # [7] version and API check
        override = json.load(open(a.groups)) if a.groups else {}  # [5] groups proposed by an agent, if any
        for mod_groups in override.values():  # fill in defaults on agent proposals
            for g in mod_groups:  # each proposed group
                g.setdefault("source", "agent")  # mark it as agent output [AI: Agentic AI]
                g.setdefault("protocol", None)  # unknown protocol unless the agent says
                g.setdefault("confidence", 0.9)  # default confidence
        os.makedirs(a.out, exist_ok=True)  # make the output folder
        extract = build_extract(ps, a.files, a.top, a.mode, override)  # facts from ONE parse [1][5]
        fresh = build_extract(ps, a.files, a.top, a.mode, {})  # a second, fresh elaboration for the verifier to compare against
        front = build_front(extract)  # the records
        checks = verify(front, extract, fresh)  # the ten checks [AI: Propose-verify]
        failed = [c for c in checks if not c["ok"]]  # the checks that failed
        names = set()  # every name a tool returned (the output scan's allowed list)
        for m in extract["modules"]:  # modules and their ports
            names.add(m["name"])  # module name
            for p in m["ports"]:  # each port
                names.update({p["name"], p["tool_name"], p["declared"]})  # RTL, tool and declared names
                if p["group"]:  # the interface name too
                    names.add(p["group"])  # add it
        for r in extract["instances"]:  # instances
            names.update(r["path"].split("."))  # every part of the path
            names.add(r["module"])  # its module
        names.update(c["net"] for c in front["connections"])  # net names
        for c in front["connections"]:  # connection ends
            names.update(c["from_tool"].split("."))  # parts of the driver end
            names.update(c["to_tool"].split("."))  # parts of the load end
        names.update(n.split(".")[-1] for r in front["review"] for n in r["id"].replace("->", ".").split("."))  # names inside review ids
        names.update(extract["portmaps"].keys())  # instance paths
        for k in list(extract["portmaps"]):  # and each part of them
            names.update(k.split("."))  # add the parts
        for rows in extract["portmaps"].values():  # port-map rows
            names.update(x["net"] for x in rows if x["net"])  # nets
            names.update(x["port"] for x in rows)  # ports
            for x in rows:  # complex connections list their nets
                names.update(x.get("nets", []))  # add them
        names.update(c["parent"] for c in front["connections"])  # parent paths
        scan_bad = output_scan({"e": extract, "f": front}, names)  # [AI: Guardrails] scan the real-name output
        red_extract = walk_names(extract, red.name)  # redact the facts (does nothing in modes A and B)
        red_front = walk_names(front, red.name)  # redact the records (does nothing in modes A and B)
        if a.mode == "C":  # in mode C scan the redacted output as well
            allowed_c = {red.name(n) for n in names}  # allowed names, after redaction
            scan_bad += output_scan({"e": red_extract, "f": red_front}, allowed_c)  # scan it
        text_extract = json.dumps(red_extract, indent=2, sort_keys=True)  # the facts as text, to measure size
        if len(text_extract.encode()) > MAX_BYTES:  # over the 1 MB cap
            for m in red_extract["modules"]:  # drop the biggest part first: Level 2 paths
                m["paths"] = []  # empty them
            red_extract["errors"].append({"code": "X_OUTPUT_TOO_BIG", "diag": "paths dropped to fit 1 MB"})  # say so in the file
        write_json(os.path.join(a.out, "nice_extract.json"), red_extract)  # the input facts [5]
        write_json(os.path.join(a.out, "design.json"), red_front)  # the output records [5]
        tcl = render_tcl(red_front)  # the Tcl text
        if tcl is None:  # jinja2 is not installed
            note = (note or "") + " jinja2 missing: design.tcl not written (pip install jinja2)"  # tell the user
        elif not failed and not scan_bad:  # emit Tcl only when every check and the scan passed
            with open(os.path.join(a.out, "design.tcl"), "w", encoding="utf-8") as fh:  # open it
                fh.write(tcl)  # write it
        if a.mode == "C":  # in mode C the name map is written, and it stays local
            write_json(os.path.join(a.out, "rename.json"), red.fwd)  # NEVER share this file
        audit = {"tool": f"nice_front {TOOL_VERSION}", "pyslang": version, "mode": a.mode, "note": note,  # who, what, how
                 "model_calls": 0, "bytes_sent_to_model": 0,  # no LLM is called here, so both are zero [AI: Guardrails]
                 "counts": {"modules": len(extract["modules"]), "instances": len(extract["instances"]),  # module and instance counts
                            "ports": sum(len(m["ports"]) for m in extract["modules"])},  # total port count
                 "review_counts": counts_for_audit(front), "review_total": len(front["review"]),  # [4] review counts and total
                 "checks": checks, "output_scan_bad": scan_bad, "slang_errors": extract["errors"]}  # check results, scan result, compiler errors
        write_json(os.path.join(a.out, "audit.json"), audit)  # the audit summary (kept locally)
        for c in checks:  # print the check table
            print(f"check {c['check']:>2} {'PASS' if c['ok'] else 'FAIL'}  {c['title']}  {c['detail'] if not c['ok'] else ''}")  # one line each
        print(f"review items: {len(front['review'])} {counts_for_audit(front)}")  # how many items a person must look at
        print(f"output scan: {'clean' if not scan_bad else scan_bad}")  # scan result
        if note:  # a version or jinja2 warning
            print(f"note: {note}")  # show it
        return 1 if (failed or scan_bad or extract["errors"]) else 0  # exit code 1 when anything failed
    except FrontError as exc:  # a known, explained failure
        print(f"error {exc}", file=sys.stderr)  # show the message
        return 2  # exit code 2 = could not run


if __name__ == "__main__":  # only when run as a script, not when imported
    sys.exit(main())  # run and pass the exit code to the shell
