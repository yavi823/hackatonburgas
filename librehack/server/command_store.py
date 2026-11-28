"""Local Chroma index for administrator-curated fridge command definitions.

The command JSON file is authoritative. Chroma only retrieves candidate IDs;
it never stores or indexes device event logs.
"""

import json
import hashlib
import math
import re
from pathlib import Path


COMMAND_ID = re.compile(r"^[A-Z][A-Z0-9_]{0,47}$")
TOKEN = re.compile(r"[a-z0-9_]+")


def local_embedding(text: str) -> list[float]:
    """Small deterministic feature-hash vector; requires no model download."""
    words = TOKEN.findall(text.lower())
    features = [(word, 1.0) for word in words]
    features.extend((f"{left}_{right}", 0.55) for left, right in zip(words, words[1:]))
    vector = [0.0] * 256
    for feature, weight in features:
        digest = hashlib.blake2b(feature.encode("utf-8"), digest_size=8).digest()
        slot = int.from_bytes(digest[:4], "little") % len(vector)
        sign = 1.0 if digest[4] & 1 else -1.0
        vector[slot] += sign * weight
    norm = math.sqrt(sum(value * value for value in vector))
    if norm:
        vector = [value / norm for value in vector]
    return vector


class CommandCatalogError(ValueError):
    pass


def load_command_catalog(path: Path) -> dict[str, dict]:
    if not path.exists():
        return {}
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as error:
        raise CommandCatalogError(f"Cannot read command catalogue: {error}") from error
    rows = data.get("commands") if isinstance(data, dict) else None
    if not isinstance(rows, list):
        raise CommandCatalogError("Catalogue must contain a 'commands' array")

    commands = {}
    for row in rows:
        if not isinstance(row, dict):
            raise CommandCatalogError("Each command entry must be a JSON object")
        command_id = row.get("command_id")
        description = row.get("description")
        parameters = row.get("parameters", {})
        if not isinstance(command_id, str) or not COMMAND_ID.fullmatch(command_id):
            raise CommandCatalogError("command_id must match ^[A-Z][A-Z0-9_]{0,47}$")
        if command_id in commands:
            raise CommandCatalogError(f"Duplicate command_id: {command_id}")
        if not isinstance(description, str) or not description.strip() or len(description) > 512:
            raise CommandCatalogError(f"{command_id}: description must be 1..512 characters")
        if not isinstance(parameters, dict):
            raise CommandCatalogError(f"{command_id}: parameters must be an object")
        for name, spec in parameters.items():
            if not isinstance(name, str) or not name or len(name) > 48 or not isinstance(spec, dict):
                raise CommandCatalogError(f"{command_id}: invalid parameter definition")
            value_type = spec.get("type")
            if value_type in {"number", "integer"}:
                minimum, maximum = spec.get("minimum"), spec.get("maximum")
                if (type(minimum) not in (int, float) or type(maximum) not in (int, float) or
                        not math.isfinite(minimum) or not math.isfinite(maximum) or minimum > maximum):
                    raise CommandCatalogError(f"{command_id}.{name}: numeric parameters need finite minimum/maximum")
            elif value_type == "string":
                if type(spec.get("maxLength")) is not int or not 1 <= spec["maxLength"] <= 512:
                    raise CommandCatalogError(f"{command_id}.{name}: string parameters need maxLength 1..512")
            elif value_type == "enum":
                if not isinstance(spec.get("values"), list) or not 1 <= len(spec["values"]) <= 64:
                    raise CommandCatalogError(f"{command_id}.{name}: enum parameters need 1..64 values")
            else:
                raise CommandCatalogError(f"{command_id}.{name}: unsupported parameter type")
        if not isinstance(row.get("autonomous_allowed", False), bool):
            raise CommandCatalogError(f"{command_id}: autonomous_allowed must be boolean")
        # Keep the source definition as the allowlist; retrieved text is never authoritative.
        normalized = dict(row)
        normalized["description"] = description.strip()
        normalized["parameters"] = parameters
        normalized["autonomous_allowed"] = row.get("autonomous_allowed", False)
        commands[command_id] = normalized
    return commands


class CommandVectorStore:
    def __init__(self, catalog_path: Path, persist_path: Path, playbook_path: Path | None = None):
        try:
            import chromadb
        except ImportError as error:
            raise RuntimeError(
                "Emergency vector search needs Chroma. Run: py -3 -m pip install -r requirements-emergency.txt"
            ) from error

        self.commands = load_command_catalog(catalog_path)
        self.playbooks = self._load_playbooks(playbook_path)
        self.client = chromadb.PersistentClient(path=str(persist_path))
        self.collection = self.client.get_or_create_collection(
            name="fridge_command_catalog",
            metadata={"hnsw:space": "cosine"},
        )
        self._synchronize_index()

    def _load_playbooks(self, path: Path | None) -> list[dict]:
        if path is None or not path.exists():
            return []
        try:
            data = json.loads(path.read_text(encoding="utf-8"))
        except (OSError, json.JSONDecodeError) as error:
            raise CommandCatalogError(f"Cannot read simulator playbooks: {error}") from error
        rows = data.get("playbooks") if isinstance(data, dict) else None
        if not isinstance(rows, list):
            raise CommandCatalogError("Playbook file must contain a 'playbooks' array")
        ids = set()
        for row in rows:
            if not isinstance(row, dict):
                raise CommandCatalogError("Each playbook entry must be a JSON object")
            card_id, title, text = row.get("id"), row.get("title"), row.get("text")
            command_id = row.get("command_id")
            if not isinstance(card_id, str) or not re.fullmatch(r"[a-z][a-z0-9_-]{0,63}", card_id) or card_id in ids:
                raise CommandCatalogError("Playbook IDs must be unique lowercase IDs")
            if not isinstance(title, str) or not title.strip() or len(title) > 120:
                raise CommandCatalogError(f"{card_id}: title must be 1..120 characters")
            if not isinstance(text, str) or not text.strip() or len(text) > 2000:
                raise CommandCatalogError(f"{card_id}: text must be 1..2000 characters")
            if command_id is not None and (not isinstance(command_id, str) or command_id not in self.commands):
                raise CommandCatalogError(f"{card_id}: command_id must refer to the command catalogue or be null")
            if not isinstance(row.get("operator_needed"), bool):
                raise CommandCatalogError(f"{card_id}: operator_needed must be boolean")
            ids.add(card_id)
        return rows

    def _synchronize_index(self):
        existing = self.collection.get(include=[]).get("ids", [])
        if existing:
            self.collection.delete(ids=existing)
        if not self.commands and not self.playbooks:
            return
        ids = [f"command:{command_id}" for command_id in sorted(self.commands)]
        ids.extend(f"playbook:{card['id']}" for card in self.playbooks)
        documents = []
        embeddings = []
        metadatas = []
        for command_id in sorted(self.commands):
            command = self.commands[command_id]
            document = (
                f"Command {command_id}. {command['description']} "
                f"Parameter schema: {json.dumps(command['parameters'], sort_keys=True)}"
            )
            documents.append(document)
            embeddings.append(local_embedding(document))
            metadatas.append({
                "kind": "command",
                "command_id": command_id,
                "autonomous_allowed": command["autonomous_allowed"],
            })
        for card in self.playbooks:
            document = f"{card['title']}. {card['text']}"
            if card.get("command_id"):
                document += f" Candidate simulator command: {card['command_id']}."
            documents.append(document)
            embeddings.append(local_embedding(document))
            metadatas.append({
                "kind": "playbook",
                "playbook_id": card["id"],
                "command_id": card.get("command_id") or "",
                "operator_needed": card["operator_needed"],
            })
        ids = [f"command:{command_id}" for command_id in sorted(self.commands)]
        ids.extend(f"playbook:{card['id']}" for card in self.playbooks)
        self.collection.add(ids=ids, documents=documents, embeddings=embeddings, metadatas=metadatas)

    def query_context(self, text: str, limit: int = 8) -> dict[str, list[dict]]:
        if (not self.commands and not self.playbooks) or not text.strip():
            return {"commands": [], "playbooks": []}
        result = self.collection.query(
            query_embeddings=[local_embedding(text[:1000])],
            n_results=min(max(1, limit), len(self.commands) + len(self.playbooks)),
            include=["documents", "metadatas", "distances"],
        )
        ids = result.get("ids", [[]])[0]
        documents = result.get("documents", [[]])[0]
        metadatas = result.get("metadatas", [[]])[0]
        distances = result.get("distances", [[]])[0]
        commands = {}
        playbooks = []
        cards_by_id = {card["id"]: card for card in self.playbooks}
        for row_id, document, metadata, distance in zip(ids, documents, metadatas, distances):
            if metadata.get("kind") == "command":
                command_id = metadata.get("command_id")
                command = self.commands.get(command_id)
                if command is not None:
                    commands[command_id] = (float(distance), dict(command))
            elif metadata.get("kind") == "playbook":
                card = cards_by_id.get(metadata.get("playbook_id"))
                if card is not None:
                    playbooks.append({
                        "id": card["id"], "title": card["title"], "text": card["text"],
                        "command_id": card.get("command_id"),
                        "operator_needed": card["operator_needed"],
                        "retrieval_distance": float(distance),
                    })
                    command_id = card.get("command_id")
                    command = self.commands.get(command_id)
                    if command is not None:
                        previous = commands.get(command_id)
                        if previous is None or float(distance) < previous[0]:
                            commands[command_id] = (float(distance), dict(command))
        command_rows = []
        for distance, item in sorted(commands.values(), key=lambda pair: pair[0]):
            item["retrieval_distance"] = distance
            command_rows.append(item)
        return {"commands": command_rows, "playbooks": playbooks}
