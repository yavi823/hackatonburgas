"""Create/synchronize the local command vector index from commands.json."""

import json
from pathlib import Path

from command_store import CommandVectorStore

HERE = Path(__file__).resolve().parent
EXAMPLE = HERE / "commands.example.json"
CATALOG = HERE / "commands.json"
PLAYBOOK_EXAMPLE = HERE / "playbooks.example.json"
PLAYBOOKS = HERE / "playbooks.json"
DATA = HERE / ".tools" / "command_vectors"

if not CATALOG.exists():
    CATALOG.write_text(EXAMPLE.read_text(encoding="utf-8"), encoding="utf-8")
else:
    catalogue_data = json.loads(CATALOG.read_text(encoding="utf-8"))
    example_data = json.loads(EXAMPLE.read_text(encoding="utf-8"))
    existing_ids = {row.get("command_id") for row in catalogue_data.get("commands", [])
                    if isinstance(row, dict)}
    added = [row for row in example_data.get("commands", [])
             if row.get("command_id") not in existing_ids]
    if added:
        catalogue_data.setdefault("commands", []).extend(added)
        CATALOG.write_text(json.dumps(catalogue_data, indent=2) + "\n", encoding="utf-8")
if not PLAYBOOKS.exists():
    PLAYBOOKS.write_text(PLAYBOOK_EXAMPLE.read_text(encoding="utf-8"), encoding="utf-8")

store = CommandVectorStore(CATALOG, DATA, PLAYBOOKS)
print(f"Local Chroma index ready at: {DATA}")
print(f"Curated command definitions indexed: {len(store.commands)}")
print(f"Curated simulator playbooks indexed: {len(store.playbooks)}")
if not store.commands:
    print("No actuator commands are configured; the agent will return proposals with no actions.")
