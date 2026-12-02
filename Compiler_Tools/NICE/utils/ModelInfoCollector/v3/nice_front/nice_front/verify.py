"""verify.py - plain-code checks of the model's answer against the exact RTL facts and the policy. No model involved."""  # what this file holds


def verify_groups(rec, port_ids, module, known_sources):  # returns a list of problems; empty list = pass
    problems = []  # collect every problem
    if rec.module != module:  # the record must be about the module that was asked for
        problems.append(f"record is for module {rec.module!r}, expected {module!r}")  # check: right module
    placed = [m.port for g in rec.groups for m in g.members] + list(rec.ungrouped)  # every placed port
    for pid in sorted(set(placed) - set(port_ids)):  # ports the agent invented
        problems.append(f"unknown port id: {pid}")  # check: no invented ports
    for pid in sorted(set(port_ids) - set(placed)):  # ports the agent forgot
        problems.append(f"port not placed: {pid}")  # check: every port accounted for
    for pid in sorted({p for p in placed if placed.count(p) > 1}):  # ports placed twice
        problems.append(f"port placed twice: {pid}")  # check: one interface per port
    names = [g.name for g in rec.groups]  # interface names
    for n in sorted({n for n in names if names.count(n) > 1}):  # reused names
        problems.append(f"duplicate interface name: {n}")  # check: unique names
    for n in names:  # each name
        if not n.isidentifier():  # must be a legal word for the Tcl writer
            problems.append(f"illegal interface name: {n!r}")  # check: legal names
    for s in sorted({s for g in rec.groups for s in g.sources} - set(known_sources)):  # citations that point at nothing
        problems.append(f"unknown policy source: {s}")  # check: no invented citations
    return problems  # keyword or port-name clashes are fixed by the Tcl writer, not rejected
