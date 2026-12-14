"""The Interface agent: groups the ports of one module into interfaces (spec sections 6 and 8)."""  # purpose
import asyncio  # runs the async SDK runner from normal code
from nice_front import tools as rtl_tools  # the read-only tools
from nice_front.agent_local import run_agent  # loop for a local model
from nice_front.agent_sdk import run_agent_sdk  # loop for the Claude Agent SDK
from nice_front.finish_tool import make_finish_tool  # the validated finish tool
from nice_front.prompts import INTERFACE_SYSTEM  # the system prompt text
from nice_front.records import GroupSet  # the answer type


def group_ports(module, index, cfg, chat_fn=None):  # returns a GroupSet for one module
    ids = [p["id"] for p in index.ports(module)]  # exact port ids from the parser
    if len(ids) < 2:  # nothing to group in a module with 0 or 1 ports
        return GroupSet(module=module, groups=[], ungrouped=ids)  # skip the model: cheaper and exact
    ctx = {}  # the finish tool stores the accepted record here
    finish = make_finish_tool(ctx, ids)  # a finish tool that checks against these ids
    task = f"Group the ports of module '{module}'."  # the job for this run
    if cfg.model.mode == "sdk":  # hosted or private model through the Agent SDK
        rec = asyncio.run(run_agent_sdk(INTERFACE_SYSTEM, task, ctx, finish))  # SDK runs the loop
    else:  # local model through Ollama
        tools = [rtl_tools.get_ports, rtl_tools.get_port_neighbors, rtl_tools.lookup_policy, finish]  # allowed tools
        rec, _trace = run_agent(INTERFACE_SYSTEM, task, tools, ctx, cfg.model.name,  # our own loop
                                cfg.model.temperature, cfg.model.max_turns, chat_fn)  # settings from config
    if rec is None:  # the agent never finished
        raise RuntimeError(f"no record for {module}")  # the caller sends the item to review
    return rec  # a validated GroupSet
