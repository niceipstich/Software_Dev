"""Typed records the Interface agent returns (spec section 8, step 2)."""  # what this file is
from pydantic import BaseModel, Field  # BaseModel validates data; Field adds limits


class Member(BaseModel):  # one port inside an interface
    port: str  # port id such as "mod2.s_data"
    role: str  # what the port does: data, valid, ready, addr ...


class InterfaceGroup(BaseModel):  # one interface of a module
    name: str  # interface name chosen by the agent
    protocol: str = "unknown"  # protocol guess; "unknown" if unsure
    members: list[Member]  # the ports that belong to this interface
    confidence: float = Field(ge=0, le=1)  # 0 to 1; pydantic rejects other values
    evidence: str  # one line: why these ports belong together


class GroupSet(BaseModel):  # the whole answer for one module
    module: str  # module name
    groups: list[InterfaceGroup]  # every interface found
    ungrouped: list[str]  # port ids that belong to no interface
