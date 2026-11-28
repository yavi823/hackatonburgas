"""Create/synchronize the local command vector index from commands.json."""

import json
from pathlib import Path

from command_store import CommandVectorStore

HERE = Path(__file__).resolve().parent
EXAMPLE = HERE / "commands.example.json"
CATALOG = HERE / "commands.json"
DATA = HERE / ".tools" / "command_vectors"

if not CATALOG.exists():
    CATALOG.write_text(EXAMPLE.read_text(encoding="utf-8"), encoding="utf-8")

store = CommandVectorStore(CATALOG, DATA)
print(f"Local Chroma index ready at: {DATA}")
print(f"Curated command definitions indexed: {len(store.commands)}")
if not store.commands:
    print("No actuator commands are configured; the agent will return proposals with no actions.")
