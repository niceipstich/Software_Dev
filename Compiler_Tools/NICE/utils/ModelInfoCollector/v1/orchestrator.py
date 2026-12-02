"""Orchestrator: bottom-up order, cache, review list, records (spec sections 5 and 9). Plain code."""  # purpose
import hashlib  # makes cache keys
import json  # reads and writes cache files
from pathlib import Path  # path handling
import networkx as nx  # module graph and levels
from nice_front.connects import derive_connects  # exact connects from port maps
from nice_front.interface_agent import group_ports  # the Interface agent
from nice_front.prompts import PROMPT_VERSION  # part of the cache key
from nice_front.records import GroupSet  # the answer type


def levels(index):  # modules in bottom-up order: leaves first
    g = nx.DiGraph()  # directed graph
    for m in index.modules():  # every module
        g.add_node(m["module"])  # make sure it exists
        for child in index.children(m["module"]):  # every module it instantiates
            g.add_edge(child, m["module"])  # edge child -> parent, so children come first
    return [sorted(level) for level in nx.topological_generations(g)]  # one sorted list per level


def _key(index, module, cfg):  # cache key for one module
    blob = json.dumps([index.ports(module), PROMPT_VERSION, cfg.model.name], sort_keys=True)  # what the answer depends on
    return hashlib.sha256(blob.encode()).hexdigest()[:16]  # short stable hash


def run(index, cfg, chat_fn=None):  # process the whole design and return the records dict
    cache = Path(cfg.run.cache_dir)  # cache folder
    cache.mkdir(parents=True, exist_ok=True)  # create it if needed
    sets, review = {}, []  # answers per module, items for a person
    for level in levels(index):  # leaves first, then their parents
        for mod in level:  # every module of this level
            f = cache / f"{_key(index, mod, cfg)}.json"  # cache file for this module
            try:  # an agent failure must not stop the run
                if f.exists():  # answered before with the same ports, prompt and model
                    rec = GroupSet.model_validate_json(f.read_text())  # reuse it
                else:  # first time
                    rec = group_ports(mod, index, cfg, chat_fn)  # ask the agent
                    f.write_text(rec.model_dump_json())  # store it for the next run
            except Exception as e:  # turn limit, bad record, model down
                review.append({"module": mod, "reason": f"agent failed: {e}"})  # a person decides
                rec = GroupSet(module=mod, groups=[], ungrouped=[p["id"] for p in index.ports(mod)])  # safe fallback
            for g in rec.groups:  # each interface found
                if g.confidence < cfg.run.review_threshold:  # not sure enough
                    review.append({"module": mod, "interface": g.name, "reason": f"confidence {g.confidence}"})  # flag
            sets[mod] = rec  # keep the answer
    mods = [{"name": m, "params": index.params(m), "ports": index.ports(m),  # exact facts from the parser
             "interfaces": [g.model_dump() for g in sets[m].groups]}  # the agent's interfaces
            for m in sorted(sets)]  # fixed order
    return {"schema": "nice-front/1",  # file format version
            "provenance": {"tool": "nice-front 0.1", "model": cfg.model.name, "prompt_version": PROMPT_VERSION},  # who made it
            "modules": mods,  # all modules
            "design": {"top": index.top, "instances": index.instances(index.top),  # top-level instances
                       "connects": derive_connects(index, index.top)},  # exact connects
            "review": review}  # items a person must look at
