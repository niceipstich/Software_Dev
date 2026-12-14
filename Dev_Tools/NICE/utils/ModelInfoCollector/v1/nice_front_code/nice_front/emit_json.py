"""Write design.json from the records (spec section 10). Plain code; the LLM never prints files."""  # purpose
import json  # standard-library JSON writer
from pathlib import Path  # path handling


def write_json(records: dict, out_dir: Path) -> Path:  # save the records as design.json
    out_dir.mkdir(parents=True, exist_ok=True)  # create the output folder if needed
    path = out_dir / "design.json"  # target file
    path.write_text(json.dumps(records, indent=2, sort_keys=True) + "\n")  # sorted keys = same bytes every run
    return path  # tell the caller where it went
