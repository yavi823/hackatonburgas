"""Verify the SHA-256 tamper-evident audit log produced by host_bridge.py."""

import hashlib
import json

LOG_FILE = "audit_log.jsonl"


def verify():
    expected_prev = "GENESIS"
    with open(LOG_FILE, "r", encoding="utf-8") as f:
        for line_no, line in enumerate(f, start=1):
            entry = json.loads(line)
            saved_hash = entry.pop("hash")
            if entry["prev_hash"] != expected_prev:
                print(f"[TAMPERING DETECTED] Скъсана верига на ред {line_no}!")
                return
            calc_hash = hashlib.sha256(
                json.dumps(entry, sort_keys=True, ensure_ascii=False).encode("utf-8")
            ).hexdigest()
            if calc_hash != saved_hash:
                print(f"[TAMPERING DETECTED] Променено съдържание на ред {line_no}!")
                return
            expected_prev = saved_hash
    print("[OK] Логът е 100% автентичен — няма следи от манипулация.")


if __name__ == "__main__":
    verify()
