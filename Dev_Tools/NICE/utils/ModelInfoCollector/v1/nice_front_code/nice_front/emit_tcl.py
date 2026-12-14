"""Write design.tcl from the records with a template (spec section 10)."""  # purpose
from pathlib import Path  # path handling
from jinja2 import Environment, FileSystemLoader  # template engine

TEMPLATE_DIR = Path(__file__).parent / "templates"  # folder that holds design.tcl.j2


def render_tcl(records: dict) -> str:  # records -> Tcl text
    env = Environment(loader=FileSystemLoader(str(TEMPLATE_DIR)),  # load templates from disk
                      trim_blocks=True, lstrip_blocks=True)  # no blank lines left by {% %} tags
    mods = []  # module data prepared for the template
    for m in sorted(records["modules"], key=lambda x: x["name"]):  # fixed order = repeatable output
        ifs = [{"name": g["name"],  # interface name
                "members": [mem["port"].split(".", 1)[1] for mem in g["members"]]}  # short port names
               for g in m["interfaces"]]  # one entry per interface
        mods.append({"name": m["name"], "ports": m["ports"], "interfaces": ifs})  # one entry per module
    design = records["design"]  # the top-level instances and connects
    return env.get_template("design.tcl.j2").render(  # fill the template
        modules=mods, instances=design["instances"], connects=design["connects"])  # with our data


def write_tcl(records: dict, out_dir: Path) -> Path:  # save design.tcl
    out_dir.mkdir(parents=True, exist_ok=True)  # create the output folder if needed
    path = out_dir / "design.tcl"  # target file
    path.write_text(render_tcl(records))  # write the rendered text
    return path  # tell the caller where it went
