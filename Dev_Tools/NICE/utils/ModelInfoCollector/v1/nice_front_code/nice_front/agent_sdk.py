"""The same agent through the Claude Agent SDK (spec section 8, step 4). Not run in testing: needs credentials."""  # purpose
import json  # tool results are JSON text
from claude_agent_sdk import tool, create_sdk_mcp_server, query, ClaudeAgentOptions, ResultMessage  # SDK parts
from nice_front import tools as rtl_tools  # the plain read-only tools


def _text(s: str) -> dict:  # wrap text in the result shape the SDK expects
    return {"content": [{"type": "text", "text": s}]}  # one text block


@tool("get_ports", "List the ports of one module, 200 per page", {"module": str, "page": int})  # name, help, schema
async def get_ports_tool(args):  # SDK tool: ports
    return _text(rtl_tools.get_ports(args["module"], args.get("page", 0)))  # reuse the plain function


@tool("get_port_neighbors", "Group ports of one module by name prefix", {"module": str})  # name, help, schema
async def neighbors_tool(args):  # SDK tool: name prefixes
    return _text(rtl_tools.get_port_neighbors(args["module"]))  # reuse the plain function


@tool("lookup_policy", "Return a policy text, for example 'interfaces'", {"topic": str})  # name, help, schema
async def policy_tool(args):  # SDK tool: policy lookup
    return _text(rtl_tools.lookup_policy(args["topic"]))  # reuse the plain function


def make_server(ctx, finish_fn):  # build the in-process tool server for one module
    @tool("save_record", "Finish the task: pass the GroupSet as a JSON string", {"record_json": str})  # finish tool
    async def finish_tool(args):  # SDK tool: finish
        return _text(finish_fn(args["record_json"]))  # validation lives in finish_tool.py
    return create_sdk_mcp_server(name="rtl", version="1.0.0",  # server name sets tool names: mcp__rtl__<tool>
                                 tools=[get_ports_tool, neighbors_tool, policy_tool, finish_tool])  # all tools


async def run_agent_sdk(system, task, ctx, finish_fn):  # one agent run on a hosted or private model
    opts = ClaudeAgentOptions(  # SDK settings
        system_prompt=system,  # the rules
        mcp_servers={"rtl": make_server(ctx, finish_fn)},  # our tools only
        allowed_tools=["mcp__rtl__get_ports", "mcp__rtl__get_port_neighbors",  # pre-approve each tool
                       "mcp__rtl__lookup_policy", "mcp__rtl__save_record"],  # by its full name
        tools=[],  # remove every built-in tool (no shell, no file access)
    )
    async for msg in query(prompt=task, options=opts):  # the SDK runs the loop and streams messages
        if isinstance(msg, ResultMessage) and msg.subtype == "success":  # final message
            break  # the finish tool has already stored the record in ctx
    return ctx.get("saved")  # None means the agent never finished: send to review
