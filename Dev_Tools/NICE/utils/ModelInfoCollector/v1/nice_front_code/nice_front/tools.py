"""Read-only tools the agent may call (spec section 7). Docstrings are what the model reads."""  # purpose
import json  # tool results are returned as JSON text
from pathlib import Path  # for reading policy files

_STATE = {"index": None, "policy_dir": "policy"}  # shared settings, filled by bind()
PAGE = 200  # rows per page, so one answer stays small


def bind(index, policy_dir="policy"):  # connect the tools to one design
    _STATE["index"] = index  # remember the RTL index
    _STATE["policy_dir"] = policy_dir  # remember where policy files are


def list_modules() -> str:  # tool: list every module
    """List every module in the design with its port and instance counts."""  # the model reads this
    return json.dumps(_STATE["index"].modules())  # small JSON answer


def get_ports(module: str, page: int = 0) -> str:  # tool: ports of one module
    """List the ports of one module, 200 per page.

    Args:
        module: A module name returned by list_modules.
        page: Zero-based page number.
    """  # the model reads this
    idx = _STATE["index"]  # the RTL index
    if module not in {m["module"] for m in idx.modules()}:  # unknown module name
        return f"error: no module {module!r}; call list_modules first"  # message the model can act on
    rows = idx.ports(module)  # all ports of the module
    part = rows[page * PAGE:(page + 1) * PAGE]  # the requested page
    more = len(rows) > (page + 1) * PAGE  # is there another page
    return json.dumps({"module": module, "page": page, "more": more, "ports": part})  # JSON answer


def get_port_neighbors(module: str) -> str:  # tool: ports that share a name prefix
    """Group the ports of one module by the text before the first underscore.

    Args:
        module: A module name returned by list_modules.
    """  # the model reads this
    groups = {}  # prefix -> port ids
    for p in _STATE["index"].ports(module):  # every port
        prefix = p["name"].split("_", 1)[0] if "_" in p["name"] else ""  # text before the first underscore
        groups.setdefault(prefix, []).append(p["id"])  # collect under the prefix
    return json.dumps({k: v for k, v in groups.items() if k and len(v) > 1})  # only real shared prefixes


def lookup_policy(topic: str) -> str:  # tool: read a rule or example file
    """Return the policy text for a topic such as 'interfaces' or 'naming'.

    Args:
        topic: File name without extension inside the policy folder.
    """  # the model reads this
    path = Path(_STATE["policy_dir"]) / f"{Path(topic).name}.md"  # Path(...).name blocks '../' tricks
    return path.read_text() if path.exists() else f"error: no policy topic {topic!r}"  # text or a clear error
