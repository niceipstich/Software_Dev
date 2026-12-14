"""finish_tool.py - the save_record tool. The agent loop stops only when this tool accepts an answer."""  # what this file holds
from pydantic import ValidationError  # raised when the JSON has the wrong shape

from .records import GroupSet  # the record type
from .tools import get_policy  # the policy: citations are checked against its passages
from .verify import verify_groups  # exact checks


def make_finish_tool(ctx, port_ids, module):  # build the finish tool for one module
    def save_record(record_json: str) -> str:
        """Finish the task. Pass the GroupSet as a JSON string.

        Args:
            record_json: JSON for one GroupSet with keys module, groups, ungrouped. Each group may list policy passage ids in sources.
        """  # the model reads this text
        try:  # parse and validate in one step
            rec = GroupSet.model_validate_json(record_json)  # checks types and limits
        except ValidationError as e:  # wrong shape
            return f"error: {e.errors()[:3]}"  # the model reads this and retries
        problems = verify_groups(rec, port_ids, module, {c["id"] for c in get_policy().chunks})  # exact checks against the parser and the policy
        if problems:  # something is wrong
            return "error: " + "; ".join(problems[:5])  # first few problems
        ctx["saved"] = rec  # accepted: the loop stops
        return "ok"  # tell the model it is done
    return save_record  # hand the tool to the caller
