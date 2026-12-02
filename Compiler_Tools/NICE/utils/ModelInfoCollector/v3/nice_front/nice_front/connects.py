"""connects.py - derives the exact connections between instances from the RTL. No model involved."""  # what this file holds


def derive_connects(index, parent, review):  # connects between instances inside one parent; problems go to review
    ports_by_id = {p["id"]: p for m in index.modules() for p in index.ports(m["module"])}  # every port by id
    drivers, loads = {}, {}  # net -> endpoints
    for p in index.ports(parent):  # the parent's own boundary ports
        if p["dir"] not in ("input", "output"):  # inout and ref have no single direction
            review.append({"module": parent, "port": p["id"], "reason": f"{p['dir']} port not used for connects"})  # never silent
            continue  # next port
        (drivers if p["dir"] == "input" else loads).setdefault(p["name"], []).append(p["name"])  # input drives, output loads
    for inst in index.instances(parent):  # every child instance
        for row in index.portmap(parent, inst["name"]):  # every connection
            pd = ports_by_id.get(row["port"])  # the child's port facts
            if pd is None:  # interface port: already reported through skipped_ports
                continue  # next connection
            end = f"{inst['name']}.{pd['name']}"  # endpoint text
            if row["net"] is None:  # unconnected, a slice or an expression
                review.append({"module": parent, "port": end, "reason": "connection is unconnected, a slice or an expression; not written"})  # never silent
                continue  # next connection
            if pd["dir"] == "output":  # drives the net
                drivers.setdefault(row["net"], []).append(end)  # add driver
            elif pd["dir"] == "input":  # loads the net
                loads.setdefault(row["net"], []).append(end)  # add load
            else:  # inout or ref
                review.append({"module": parent, "port": end, "reason": f"{pd['dir']} connection not written"})  # never silent
    for n in sorted(set(loads) - set(drivers)):  # nets that are read but have no driver here
        review.append({"module": parent, "net": n, "reason": "net has loads but no instance or input-port driver (driven by logic in the parent?)"})  # flag it
    return [{"net": n, "driver": drivers[n][0], "loads": loads[n], "multi_driver": len(drivers[n]) > 1}  # one connect per net
            for n in sorted(drivers) if loads.get(n)]  # only nets with a load
