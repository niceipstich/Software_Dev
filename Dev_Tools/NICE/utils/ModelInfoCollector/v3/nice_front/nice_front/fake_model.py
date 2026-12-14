"""fake_model.py - a tiny rule-based stand-in for the model, so the tool runs without Ollama. It calls every tool once."""  # what this file holds
import json  # tool results and the answer are JSON
import re  # finds the module name inside the task text
from types import SimpleNamespace  # stand-ins for Ollama response objects


def _reply(name, **args):  # a response that asks for one tool call
    call = SimpleNamespace(function=SimpleNamespace(name=name, arguments=args))  # the tool call
    return SimpleNamespace(message=SimpleNamespace(content="", tool_calls=[call]))  # the response


def rule_chat(model, messages, tools, options=None):  # same signature as ollama.chat
    module = re.search(r"module '([^']+)'", messages[1]["content"]).group(1)  # module name from the task
    tool_msgs = [m for m in messages if isinstance(m, dict) and m.get("role") == "tool"]  # tool results so far
    n = len(tool_msgs)  # how many tools were called
    if n == 0:  # first turn
        return _reply("get_ports", module=module)  # look at the ports
    if n == 1:  # second turn
        return _reply("get_interface_candidates", module=module)  # ask for hints
    if n == 2:  # third turn
        return _reply("search_policy", query="valid ready handshake data")  # look up the policy
    if n == 3:  # fourth turn
        return _reply("find_similar_modules", module=module)  # look at earlier modules
    hits = json.loads(tool_msgs[2]["content"]).get("results", [])  # policy passages that came back
    sources = [hits[0]["id"]] if hits else []  # cite the best one
    by_prefix = {}  # prefix -> ports
    for p in json.loads(tool_msgs[0]["content"])["ports"]:  # ports the tool returned
        prefix = p["name"].split("_", 1)[0] if "_" in p["name"] else ""  # text before the first underscore
        by_prefix.setdefault(prefix, []).append(p)  # collect
    groups, ungrouped = [], []  # the answer being built
    for prefix, plist in by_prefix.items():  # each candidate group
        if prefix and len(plist) >= 2:  # shared prefix, two or more ports
            groups.append({"name": prefix, "protocol": "unknown", "confidence": 0.9,  # one interface
                           "evidence": f"ports share the prefix {prefix}_",  # why
                           "sources": sources,  # policy passage cited
                           "members": [{"port": p["id"], "role": p["name"].split("_", 1)[1]} for p in plist]})  # role = suffix
        else:  # no group
            ungrouped += [p["id"] for p in plist]  # leave alone
    return _reply("save_record", record_json=json.dumps({"module": module, "groups": groups, "ungrouped": ungrouped}))  # finish
