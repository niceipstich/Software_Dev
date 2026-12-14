"""orchestrator.py - runs the agent on every module (leaves first) and assembles the records dict."""  # what this file holds
import networkx as nx  # module graph and bottom-up levels

from . import tools  # remember(), reset_memory(), get_policy()
from .connects import derive_connects  # exact connects
from .interface_agent import group_ports  # the interface agent
from .prompts import PROMPT_VERSION  # written into design.json
from .records import GroupSet  # the record type


def levels(index):  # modules in bottom-up order, leaves first
    g = nx.DiGraph()  # directed graph
    for m in index.modules():  # every module
        g.add_node(m["module"])  # make sure it exists
        for child in index.children(m["module"]):  # every child module
            g.add_edge(child, m["module"])  # edge child -> parent
    return [sorted(level) for level in nx.topological_generations(g)]  # one sorted list per level


def build_records(index, args, chat_fn, traces=None):  # run every module and build the records dict
    sets, review = {}, []  # answers, items for a person
    tools.reset_memory()  # groupings learned in this run start empty
    for w in index.warnings:  # things the RTL walk could not follow
        if w not in review:  # one entry per problem
            review.append(w)  # a person decides
    for level in levels(index):  # leaves first
        for mod in level:  # each module
            try:  # an agent failure must not stop the run
                rec = group_ports(mod, index, args, chat_fn, traces)  # ask the agent
            except Exception as e:  # turn limit, model down, bad record
                review.append({"module": mod, "reason": f"agent failed: {e}"})  # a person decides
                rec = GroupSet(module=mod, groups=[], ungrouped=[p["id"] for p in index.ports(mod)])  # safe fallback
            else:  # the agent finished and its record passed every check
                tools.remember(index, mod, rec, args.threshold)  # later modules can look at it
            for sk in index.skipped_ports(mod):  # ports the index could not extract
                review.append({"module": mod, "port": sk["id"], "reason": f"{sk['kind']} not extracted"})  # never silent
            for g in rec.groups:  # each interface
                if g.confidence < args.threshold:  # not sure enough
                    review.append({"module": mod, "interface": g.name, "reason": f"confidence {g.confidence}"})  # flag it
            if mod != index.top and index.children(mod):  # only the top level hierarchy is written
                review.append({"module": mod, "reason": "instances and connects inside this module are not written"})  # never silent
            sets[mod] = rec  # keep the answer
    connects = derive_connects(index, index.top, review)  # exact connects of the top module
    for c in connects:  # check each connect
        if c["multi_driver"]:  # more than one driver on a net
            review.append({"module": index.top, "net": c["net"], "reason": "net has more than one driver"})  # flag it
    mods = [{"name": m, "params": index.params(m), "ports": index.ports(m), "interfaces": [g.model_dump() for g in sets[m].groups]}
            for m in sorted(sets)]  # exact facts plus the agent's interfaces
    return {"schema": "nice-front/1", "provenance": {"tool": "nice-front single 0.3", "model": args.model, "prompt_version": PROMPT_VERSION, "policy_sha": tools.get_policy().digest},
            "modules": mods, "design": {"top": index.top, "instances": index.instances(index.top), "connects": connects}, "review": review}  # records
