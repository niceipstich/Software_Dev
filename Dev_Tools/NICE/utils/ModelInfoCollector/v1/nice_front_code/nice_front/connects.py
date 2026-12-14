"""Derive connects from port maps with plain code (exact, no model)."""  # purpose


def derive_connects(index, parent):  # connects between instances inside one parent module
    ports_by_id = {p["id"]: p for m in index.modules() for p in index.ports(m["module"])}  # every port by id
    drivers, loads = {}, {}  # net name -> list of endpoints
    for p in index.ports(parent):  # the parent's own boundary ports
        side = drivers if p["dir"] == "input" else loads  # a parent input drives the inside; an output is a load
        side.setdefault(p["name"], []).append(p["name"])  # boundary ports keep their real name
    for inst in index.instances(parent):  # every child instance
        for row in index.portmap(parent, inst["name"]):  # every port connection of that child
            if row["net"] is None:  # slice, expression or unconnected: not handled here
                continue  # skip it (the Connect agent would handle these)
            pd = ports_by_id[row["port"]]  # the child's port facts
            end = f"{inst['name']}.{pd['name']}"  # endpoint text "instance.port"
            if pd["dir"] == "output":  # a child output drives the net
                drivers.setdefault(row["net"], []).append(end)  # add as driver
            elif pd["dir"] == "input":  # a child input loads the net
                loads.setdefault(row["net"], []).append(end)  # add as load
    result = []  # final connect list
    for net in sorted(drivers):  # fixed order so output is repeatable
        if loads.get(net):  # a net with at least one load
            result.append({"net": net, "driver": drivers[net][0], "loads": loads[net],  # first driver, all loads
                           "multi_driver": len(drivers[net]) > 1})  # flag a net with several drivers
    return result  # list of connect dicts
