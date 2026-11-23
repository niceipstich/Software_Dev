"""Fake chat functions so the whole flow can be tested with no real model (spec section 15, test layer 3)."""  # purpose
import json  # builds tool arguments and reads tool results
import re  # finds the module name inside the task text
from types import SimpleNamespace  # lightweight stand-ins for Ollama's response objects


def _reply(name, **args):  # build a response that asks for one tool call
    call = SimpleNamespace(function=SimpleNamespace(name=name, arguments=args))  # the tool call
    return SimpleNamespace(message=SimpleNamespace(content="", tool_calls=[call]))  # the response


def scripted_chat(steps):  # a model that replays a fixed list of (tool name, arguments) steps
    it = iter(steps)  # step iterator

    def chat(model, messages, tools, options=None):  # same call shape as ollama.chat
        name, args = next(it)  # next scripted step
        return _reply(name, **args)  # ask for that tool
    return chat  # hand back the fake chat function


def rule_chat(model, messages, tools, options=None):  # a tiny rule-based stand-in for a real model
    task = messages[1]["content"]  # the user message holds the module name
    module = re.search(r"module '([^']+)'", task).group(1)  # pull the module name out
    tool_msgs = [m for m in messages if isinstance(m, dict) and m.get("role") == "tool"]  # tool results so far
    if not tool_msgs:  # first turn: look at the ports
        return _reply("get_ports", module=module)  # ask for the ports
    ports = json.loads(tool_msgs[0]["content"])["ports"]  # the ports the tool returned
    by_prefix = {}  # prefix -> port ids
    for p in ports:  # sort ports by the text before the first underscore
        prefix = p["name"].split("_", 1)[0] if "_" in p["name"] else ""  # no underscore = no prefix
        by_prefix.setdefault(prefix, []).append(p)  # collect
    groups, ungrouped = [], []  # the answer being built
    for prefix, plist in by_prefix.items():  # each candidate group
        if prefix and len(plist) >= 2:  # shared prefix with 2 or more ports
            members = [{"port": p["id"], "role": p["name"].split("_", 1)[1]} for p in plist]  # role = suffix
            groups.append({"name": prefix, "protocol": "unknown", "members": members,  # one interface
                           "confidence": 0.9, "evidence": f"ports share the prefix {prefix}_"})  # why
        else:  # no group
            ungrouped += [p["id"] for p in plist]  # leave these alone
    record = {"module": module, "groups": groups, "ungrouped": ungrouped}  # the GroupSet as a dict
    return _reply("save_record", record_json=json.dumps(record))  # finish
