"""Plain-code checks on an agent answer (spec section 11, checks 1, 3 and 9). No model here."""  # purpose
from nice_front.records import GroupSet  # the record type being checked


def verify_groups(rec: GroupSet, port_ids: list[str]) -> list[str]:  # returns a list of problems, empty = pass
    problems = []  # collect every problem found
    placed = [m.port for g in rec.groups for m in g.members] + list(rec.ungrouped)  # every port the agent placed
    known = set(port_ids)  # the exact ports from the parser
    for pid in sorted(set(placed) - known):  # ports the agent invented
        problems.append(f"unknown port id: {pid}")  # check 1: no invented ports
    for pid in sorted(known - set(placed)):  # ports the agent forgot
        problems.append(f"port not placed: {pid}")  # check 1: every port accounted for
    seen = set()  # ports already counted once
    for pid in placed:  # walk all placements in order
        if pid in seen:  # same port placed twice
            problems.append(f"port placed twice: {pid}")  # check 3: one interface per port
        seen.add(pid)  # remember it
    names = [g.name for g in rec.groups]  # interface names in this module
    for n in sorted({n for n in names if names.count(n) > 1}):  # names used more than once
        problems.append(f"duplicate interface name: {n}")  # check 9: names must be unique
    for g in rec.groups:  # each interface
        if not g.name.isidentifier():  # name must be a legal word for the Tcl emitter
            problems.append(f"illegal interface name: {g.name!r}")  # check 9: legal names
    return problems  # empty list means the record passed
