"""Command line entry point (spec section 14). Run: python -m nice_front.cli <rtl files> --top <module>"""  # purpose
from pathlib import Path  # path handling
import typer  # builds the command line from the function signature
from nice_front import tools as rtl_tools  # bind the tools to the design
from nice_front.config import load_config  # reads config.toml
from nice_front.emit_json import write_json  # writes design.json
from nice_front.emit_tcl import write_tcl  # writes design.tcl
from nice_front.orchestrator import run as run_design  # the main flow
from nice_front.rtl_index import Index  # exact RTL facts

app = typer.Typer(add_completion=False)  # the command line app


@app.command()  # one command, so no sub-command word is needed
def main(files: list[Path] = typer.Argument(..., help="RTL files"),  # one or more RTL files
         top: str = typer.Option(None, help="top module name"),  # optional top module
         config: Path = typer.Option(Path(__file__).parent / "config.toml", help="config file"),  # settings
         out: Path = typer.Option(Path("out"), help="output folder")):  # where the two files go
    cfg = load_config(config)  # read settings
    index = Index(files, top)  # step 1 and 2: elaborate and index the RTL
    rtl_tools.bind(index, cfg.run.policy_dir)  # let the tools see this design
    records = run_design(index, cfg)  # steps 3 and 4: agents plus checks
    j = write_json(records, out)  # step 6: design.json
    t = write_tcl(records, out)  # step 6: design.tcl
    typer.echo(f"wrote {j} and {t}; {len(records['review'])} item(s) need review")  # one-line result


if __name__ == "__main__":  # run directly with python -m
    app()  # start the command line
