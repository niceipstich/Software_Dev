"""records.py - the typed records the model must answer with. pydantic checks the shape for us."""  # what this file holds
from pydantic import BaseModel, Field  # typed records and validation


class Member(BaseModel):  # one port inside an interface
    port: str  # port id such as "mod2.s_data"
    role: str  # what the port does: data, valid, ready ...


class InterfaceGroup(BaseModel):  # one interface of a module
    name: str  # interface name chosen by the agent
    protocol: str = "unknown"  # protocol guess
    members: list[Member]  # the ports in this interface
    confidence: float = Field(ge=0, le=1)  # 0 to 1
    evidence: str  # one line: why these ports belong together
    sources: list[str] = Field(default_factory=list)  # ids of policy passages (from search_policy) that support this group


class GroupSet(BaseModel):  # the whole answer for one module
    module: str  # module name
    groups: list[InterfaceGroup]  # every interface found
    ungrouped: list[str]  # port ids in no interface
