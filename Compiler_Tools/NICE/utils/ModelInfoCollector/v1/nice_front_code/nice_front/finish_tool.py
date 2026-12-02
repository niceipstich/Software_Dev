"""The finish tool: the agent ends its run by calling this (spec section 8, step 2)."""  # purpose
from pydantic import ValidationError  # raised when JSON does not match the record
from nice_front.records import GroupSet  # the record the agent must return
from nice_front.verify import verify_groups  # plain-code checks


def make_finish_tool(ctx: dict, port_ids: list[str]):  # build a finish tool tied to one module
    def save_record(record_json: str) -> str:  # the function the model will call
        """Finish the task. Pass the GroupSet as a JSON string.

        Args:
            record_json: JSON for one GroupSet with keys module, groups, ungrouped.
        """  # the model reads this
        try:  # parse and validate in one step
            rec = GroupSet.model_validate_json(record_json)  # checks types and limits
        except ValidationError as e:  # wrong shape
            return f"error: {e.errors()[:3]}"  # the model reads this and retries
        problems = verify_groups(rec, port_ids)  # exact checks against the parser's ports
        if problems:  # something is wrong
            return "error: " + "; ".join(problems[:5])  # first few problems, so the model can fix them
        ctx["saved"] = rec  # accepted: the loop sees this and stops
        return "ok"  # tell the model it is done
    return save_record  # hand the tool to the caller
