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
if not PLAYBOOKS.exists():
    PLAYBOOKS.write_text(PLAYBOOK_EXAMPLE.read_text(encoding="utf-8"), encoding="utf-8")

store = CommandVectorStore(CATALOG, DATA, PLAYBOOKS)
print(f"Local Chroma index ready at: {DATA}")
print(f"Curated command definitions indexed: {len(store.commands)}")
print(f"Curated simulator playbooks indexed: {len(store.playbooks)}")
if not store.commands:
    print("No actuator commands are configured; the agent will return proposals with no actions.")
