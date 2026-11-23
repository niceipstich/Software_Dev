"""The agent loop for a local model through Ollama (spec section 8, step 3)."""  # purpose
from ollama import chat as ollama_chat  # Ollama's chat call: sends messages and tools to the model


def run_agent(system, task, tools, ctx, model, temperature=0.0, max_turns=15, chat_fn=None):  # one agent run
    chat_fn = chat_fn or ollama_chat  # tests pass a fake chat function; normal runs use Ollama
    by_name = {t.__name__: t for t in tools}  # tool name -> Python function
    messages = [{"role": "system", "content": system},  # the rules
                {"role": "user", "content": task}]  # the job for this module
    for _ in range(max_turns):  # hard limit on model calls
        resp = chat_fn(model=model, messages=messages, tools=tools,  # ask the model what to do next
                       options={"temperature": temperature})  # 0 = most repeatable
        messages.append(resp.message)  # the model's reply becomes part of its memory
        calls = resp.message.tool_calls  # tool calls the model asked for, or None
        if not calls:  # the model wrote text only
            messages.append({"role": "user", "content": "Call save_record to finish."})  # push it to finish
            continue  # ask again
        for tc in calls:  # run every requested tool
            fn = by_name.get(tc.function.name)  # find the Python function
            try:  # a tool error must never crash the loop
                out = fn(**tc.function.arguments) if fn else "error: unknown tool"  # call it with the model's arguments
            except Exception as e:  # any failure inside the tool
                out = f"error: {e}"  # return the error text so the model can adapt
            messages.append({"role": "tool", "tool_name": tc.function.name, "content": str(out)})  # result goes back
        if ctx.get("saved"):  # the finish tool accepted a record
            return ctx["saved"], messages  # answer plus the full trace (kept as evidence)
    raise RuntimeError("agent hit the turn limit")  # send the item to human review
