"""Offline tests for the whole flow, using fake models (no Ollama needed)."""  # purpose
import json  # builds record text
from pathlib import Path  # path handling
import pytest  # test runner
from nice_front import tools as rtl_tools  # tools under test
from nice_front.agent_local import run_agent  # loop under test
from nice_front.config import Config  # default settings
from nice_front.connects import derive_connects  # exact connects
from nice_front.emit_tcl import render_tcl  # Tcl writer
from nice_front.fake_model import rule_chat, scripted_chat  # fake models
from nice_front.finish_tool import make_finish_tool  # finish tool
from nice_front.orchestrator import levels, run  # main flow
from nice_front.rtl_index import Index  # exact RTL facts

SAMPLES = Path(__file__).parent.parent / "rtl_samples"  # folder with the sample RTL
FILES = [SAMPLES / "top.sv", SAMPLES / "mod2.sv"]  # the two sample files


@pytest.fixture()  # build the index once per test
def index():  # fixture that returns an Index
    idx = Index(FILES, "top")  # elaborate the sample design
    rtl_tools.bind(idx, str(Path(__file__).parent.parent / "policy"))  # point the tools at it
    return idx  # give it to the test


def test_ports_are_exact(index):  # ports come from the parser, not the model
    ports = {p["name"]: p for p in index.ports("mod2")}  # by name
    assert ports["s_data"]["msb"] == 7 and ports["s_data"]["lsb"] == 0  # parameter W=8 resolved
    assert ports["s_ready"]["dir"] == "output"  # direction is exact


def test_levels_are_bottom_up(index):  # children come before parents
    order = [m for lvl in levels(index) for m in lvl]  # flatten the levels
    assert order.index("mod1") < order.index("top") and order.index("mod2") < order.index("top")  # leaves first


def test_connects_are_derived(index):  # nets between instances come from port maps
    c = {x["net"]: x for x in derive_connects(index, "top")}  # by net name
    assert c["mid"]["driver"] == "A.b" and c["mid"]["loads"] == ["B.s_data"]  # A.b drives B.s_data


def test_finish_tool_rejects_bad_record(index):  # a record with a missing port is refused
    ctx = {}  # finish tool stores here
    finish = make_finish_tool(ctx, [p["id"] for p in index.ports("mod2")])  # tool for mod2
    bad = json.dumps({"module": "mod2", "groups": [], "ungrouped": ["mod2.clk"]})  # most ports missing
    assert finish(bad).startswith("error") and "saved" not in ctx  # refused, nothing saved


def test_loop_retries_after_error(index):  # the model fixes its mistake after reading the error text
    ids = [p["id"] for p in index.ports("mod1")]  # both ports of mod1
    bad = json.dumps({"module": "mod1", "groups": [], "ungrouped": ids[:1]})  # forgets one port
    good = json.dumps({"module": "mod1", "groups": [], "ungrouped": ids})  # places every port
    ctx = {}  # finish tool stores here
    finish = make_finish_tool(ctx, ids)  # tool for mod1
    chat = scripted_chat([("save_record", {"record_json": bad}), ("save_record", {"record_json": good})])  # two tries
    rec, trace = run_agent("rules", "task", [finish], ctx, "fake", chat_fn=chat)  # run the loop
    assert rec.module == "mod1" and len(trace) >= 5  # accepted on the second try


def test_loop_stops_at_turn_limit():  # a model that never finishes is stopped
    chat = scripted_chat([("nothing", {})] * 3)  # keeps calling an unknown tool
    with pytest.raises(RuntimeError):  # the loop must give up
        run_agent("rules", "task", [], {}, "fake", max_turns=3, chat_fn=chat)  # three turns only


def test_full_flow_with_fake_model(index, tmp_path):  # records and Tcl for the whole design
    cfg = Config()  # default settings
    cfg.run.cache_dir = str(tmp_path / "cache")  # keep the cache out of the project
    records = run(index, cfg, chat_fn=rule_chat)  # run every module through the fake model
    mod2 = next(m for m in records["modules"] if m["name"] == "mod2")  # the mod2 record
    assert {g["name"] for g in mod2["interfaces"]} == {"s", "m"}  # s_* and m_* became interfaces
    tcl = render_tcl(records)  # write the Tcl text
    assert "connect A.b B.s_data" in tcl and "Interface s { s_data s_valid s_ready }" in tcl  # key lines present
