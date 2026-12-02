"""emit_json.py - writes the records dict as design.json."""  # what this file holds
import json  # writes JSON text


def write_json(records, path):  # save design.json
    path.write_text(json.dumps(records, indent=2, sort_keys=True) + "\n")  # sorted keys = same bytes every run
