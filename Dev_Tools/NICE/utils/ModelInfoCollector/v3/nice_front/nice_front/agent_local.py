"""agent_local.py - the agent loop: ask the model, run the tools it calls, stop when save_record accepts.

Also keeps a trace of every tool call and stops the model from repeating an identical call."""  # what this file holds
import json  # identity of a tool call


def run_agent(system, task, tools, ctx, model, temperature, max_turns, chat_fn):  # one agent run; ctx also receives the trace
    by_name = {t.__name__: t for t in tools}  # tool name -> Python function
    messages = [{"role": "system", "content": system}, {"role": "user", "content": task}]  # the agent memory
    trace, seen = [], set()  # what happened, calls already made
    ctx["trace"] = trace  # the caller can read it, even after a failure
    for turn in range(1, max_turns + 1):  # hard limit on model calls
        ctx["turns"] = turn  # how many model calls so far
        resp = chat_fn(model=model, messages=messages, tools=tools, options={"temperature": temperature})  # ask the model
        messages.append(resp.message)  # its reply joins the memory
        calls = resp.message.tool_calls  # requested tool calls, or None
        if not calls:  # text only
            messages.append({"role": "user", "content": "Call save_record to finish."})  # push it to finish
            continue  # ask again
        for tc in calls:  # run each requested tool
            name, call_args = tc.function.name, (tc.function.arguments or {})  # tool name and arguments
            key = (name, json.dumps(call_args, sort_keys=True, default=str))  # identity of this call
            repeat = name != "save_record" and key in seen  # same call again (save_record may be retried after an error)
            seen.add(key)  # remember it
            fn = by_name.get(name)  # find the function
            if repeat:  # nothing new would come back
                out = f"note: you already called {name} with these arguments; the result has not changed. Use what you have and call save_record."  # nudge
            else:  # run it
                try:  # a tool error must never crash the loop
                    out = fn(**call_args) if fn else "error: unknown tool"  # call it
                except Exception as e:  # any failure inside the tool
                    out = f"error: {e}"  # give the error text to the model
            trace.append({"turn": turn, "tool": name, "args": key[1][:200], "result_chars": len(str(out)), "repeat": repeat, "error": str(out).startswith("error")})  # one trace row
            messages.append({"role": "tool", "tool_name": name, "content": str(out)})  # result joins the memory
        if ctx.get("saved"):  # the finish tool accepted a record
            return ctx["saved"]  # done
    raise RuntimeError("agent hit the turn limit")  # the caller sends it to review
