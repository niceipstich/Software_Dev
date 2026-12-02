"""interface_agent.py - the interface agent: groups the ports of ONE module into interfaces."""  # what this file holds
from .agent_local import run_agent  # the agent loop
from .finish_tool import make_finish_tool  # the save_record tool
from .prompts import SYSTEM  # the system prompt
from .records import GroupSet  # the record type
from .tools import get_ports, get_interface_candidates, search_policy, lookup_policy, find_similar_modules  # read-only tools


def group_ports(module, index, args, chat_fn, traces=None):  # returns a GroupSet for one module
    ids = [p["id"] for p in index.ports(module)]  # exact port ids
    if len(ids) < 2:  # nothing to group
        return GroupSet(module=module, groups=[], ungrouped=ids)  # skip the model
    ctx = {}  # the finish tool stores the record here, the loop stores the trace
    finish = make_finish_tool(ctx, ids, module)  # finish tool for these ids
    tools = [get_ports, get_interface_candidates, search_policy, lookup_policy, find_similar_modules, finish]  # allowed tools
    try:  # the trace is kept even when the run fails
        return run_agent(SYSTEM, f"Group the ports of module '{module}'.", tools, ctx,  # system prompt and task
                         args.model, args.temperature, args.max_turns, chat_fn)  # settings
    finally:  # success or failure
        if traces is not None:  # the caller wants traces
            traces[module] = {"turns": ctx.get("turns", 0), "saved": "saved" in ctx, "calls": ctx.get("trace", [])}  # what the agent did
