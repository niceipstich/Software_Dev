"""tools.py - the read-only tools the model may call, and the shared state they read. Their docstrings are what the model reads.

Tools: get_ports, get_interface_candidates, search_policy, lookup_policy, find_similar_modules."""  # what this file holds
import json  # tool answers are JSON text
import re  # clock and reset names

from .policy_index import PolicyIndex, load_policy  # the policy knowledge base

PAGE = 200  # rows per page in the get_ports tool
_STATE = {"index": None, "policy": None, "memory": []}  # the design, the policy, and groupings learned earlier in this run
_ROLES = {"data": "data", "dat": "data", "d": "data", "valid": "valid", "vld": "valid", "v": "valid", "ready": "ready", "rdy": "ready", "r": "ready",
          "addr": "addr", "last": "last", "keep": "keep", "strb": "strb", "id": "id", "user": "user", "resp": "resp", "en": "en", "ack": "ack", "req": "req"}  # port-name suffix -> role guess
_CLK_RST_RE = re.compile(r"^(clk|clock|rst|reset|resetn|rstn)$|(^clk_|_clk$|_clock$|^rst_|_rst$|_rst_n$|_rstn$|_reset$|_reset_n$)", re.I)  # clock and reset names


# ---- shared state: set by cli.py and orchestrator.py, read by the tools
def set_index(index):  # called once before any agent runs
    _STATE["index"] = index  # let the tools see this design


def set_policy(policy):  # called once before any agent runs
    _STATE["policy"] = policy  # let the tools search this policy


def get_policy():  # the policy index; built from the built-in files if cli.py did not set one
    if _STATE["policy"] is None:  # not set yet
        _STATE["policy"] = PolicyIndex(load_policy())  # built-in knowledge base only
    return _STATE["policy"]  # the index


def reset_memory():  # forget the groupings learned so far (start of a run)
    _STATE["memory"] = []  # empty


def _clip(text, n):  # shorten free text that came from the model before it is shown to the model again
    return str(text)[:n]  # first n characters


def _tokens(names):  # word set of a list of port names; used to compare modules
    return {t for n in names for t in n.lower().split("_") if t}  # pieces between underscores


def _known_module(module):  # is this a module of the design
    return module in {m["module"] for m in _STATE["index"].modules()}  # yes or no


def remember(index, module, rec, threshold):  # keep a verified, confident grouping so later modules can look at it
    groups = [g for g in rec.groups if g.confidence >= threshold]  # only groups the agent was sure about
    if not groups:  # nothing worth keeping
        return  # skip
    _STATE["memory"].append({"module": module, "tokens": _tokens(p["name"] for p in index.ports(module)),  # what the module looked like
                             "groups": [{"name": g.name, "protocol": _clip(g.protocol, 40),  # and how it was grouped
                                         "members": [f"{m.port.split('.', 1)[1]}:{_clip(m.role, 30)}" for m in g.members]} for g in groups]})  # port:role


# ---- the tools
def get_ports(module: str, page: int = 0) -> str:
    """List the ports of one module, 200 per page.

    Args:
        module: A module name from the design.
        page: Zero-based page number.
    """  # the model reads this text
    idx = _STATE["index"]  # the RTL index
    if not _known_module(module):  # unknown module
        return f"error: no module {module!r}"  # message the model can act on
    rows = idx.ports(module)  # all ports of the module
    more = len(rows) > (page + 1) * PAGE  # is there another page
    return json.dumps({"module": module, "page": page, "more": more, "ports": rows[page * PAGE:(page + 1) * PAGE]})  # JSON answer


def get_interface_candidates(module: str) -> str:
    """Suggest candidate interfaces for one module: ports grouped by name prefix, with role guesses and warnings.
    Role guesses come from port-name suffixes and are hints only. Clock and reset ports are listed separately.

    Args:
        module: A module name from the design.
    """  # the model reads this text
    if not _known_module(module):  # unknown module
        return f"error: no module {module!r}"  # message the model can act on
    groups, special = {}, []  # prefix -> (port, suffix) rows, clock and reset port ids
    for p in _STATE["index"].ports(module):  # every port
        if _CLK_RST_RE.search(p["name"]):  # clock or reset
            special.append(p["id"])  # kept out of the groups
        elif "_" in p["name"]:  # has a prefix
            prefix, rest = p["name"].split("_", 1)  # text before and after the first underscore
            groups.setdefault(prefix, []).append((p, rest))  # collect under the prefix
    out = []  # candidates
    for prefix, rows in groups.items():  # every prefix
        if len(rows) < 2:  # one port is not a group
            continue  # next prefix
        members = [{"port": p["id"], "dir": p["dir"], "role_guess": _ROLES.get(rest.lower(), "other:" + rest)} for p, rest in rows]  # one row per port
        by_role = {m["role_guess"]: m["dir"] for m in members}  # role -> direction
        notes = []  # warnings
        if "valid" in by_role and "ready" in by_role:  # both handshake ports present
            if by_role["valid"] == by_role["ready"]:  # a handshake needs opposite directions
                notes.append("valid and ready have the same direction; a handshake needs opposite directions")  # warn
        elif "valid" in by_role:  # valid alone
            notes.append("valid without ready: streaming interface, lower the confidence")  # warn
        elif "ready" in by_role:  # ready alone
            notes.append("ready without valid: check the names")  # warn
        handshake = "valid" in by_role and "ready" in by_role and by_role["valid"] != by_role["ready"]  # looks like a real handshake
        out.append({"prefix": prefix, "handshake": handshake, "members": members, "notes": notes})  # one candidate
    return json.dumps({"candidates": out, "clock_reset_ports": special})  # JSON answer


def search_policy(query: str, top_k: int = 3) -> str:
    """Search the policy knowledge base and return the best matching passages with their ids.
    Cite the ids in the sources field of the groups they support.

    Args:
        query: A few search words, for example 'valid ready handshake' or 'axi channels'.
        top_k: How many passages to return, 1 to 5.
    """  # the model reads this text
    try:  # the model may send the number as text
        k = max(1, min(5, int(top_k)))  # keep it between 1 and 5
    except (TypeError, ValueError):  # not a number
        k = 3  # default
    hits = get_policy().search(str(query), k)  # BM25 search
    if not hits:  # nothing matched
        return json.dumps({"results": [], "note": "no passage matched; try other words or call lookup_policy"})  # tell the model what to do
    return json.dumps({"results": hits})  # JSON answer


def lookup_policy(topic: str) -> str:
    """Return the whole policy text for a topic such as 'interfaces', 'handshake', 'axi', 'clock_reset' or 'naming'.

    Args:
        topic: Policy topic name.
    """  # the model reads this text
    topics = get_policy().topics  # topic -> text
    return topics[topic] if topic in topics else f"error: no policy topic {topic!r}; available: {sorted(topics)}"  # text or a clear error


def find_similar_modules(module: str, top_k: int = 2) -> str:
    """Find modules already grouped in this run whose port names look like this module's, and show how they were grouped.
    Use it to stay consistent. Only copy a grouping when the ports really match.

    Args:
        module: A module name from the design.
        top_k: How many similar modules to return, 1 to 3.
    """  # the model reads this text
    if not _known_module(module):  # unknown module
        return f"error: no module {module!r}"  # message the model can act on
    try:  # the model may send the number as text
        k = max(1, min(3, int(top_k)))  # keep it between 1 and 3
    except (TypeError, ValueError):  # not a number
        k = 2  # default
    mine = _tokens(p["name"] for p in _STATE["index"].ports(module))  # this module's name pieces
    scored = []  # (similarity, memory entry)
    for e in _STATE["memory"]:  # modules grouped earlier in this run
        if e["module"] == module:  # not itself
            continue  # next entry
        union = mine | e["tokens"]  # all pieces
        sim = len(mine & e["tokens"]) / len(union) if union else 0.0  # Jaccard similarity
        if sim >= 0.3:  # similar enough to be useful
            scored.append((sim, e))  # keep it
    scored.sort(key=lambda x: (-x[0], x[1]["module"]))  # most similar first
    if not scored:  # nothing similar yet
        return json.dumps({"results": [], "note": "no similar module has been grouped yet"})  # say so
    return json.dumps({"results": [{"module": e["module"], "similarity": round(s, 2), "interfaces": e["groups"]} for s, e in scored[:k]]})  # JSON answer
