# Emergency-agent architecture (design + prototype boundary)

## Research basis

This is an operational-technology (OT) control problem: software receives real sensor signals and may influence a physical refrigeration system. NIST SP 800-82 says OT security has to preserve safety, reliability, and performance as well as cybersecurity. The LLM therefore belongs in a supervisory/advisory layer; the independent guardian and deterministic controls remain the safety layer. [NIST SP 800-82 Rev. 3](https://csrc.nist.gov/pubs/sp/800/82/r3/final)

Fridge event logs are an indirect prompt-injection source. OWASP states that models do not have a reliable architectural distinction between instructions and data, and that prompt wording is only a partial mitigation. Its recommendations include strict output schemas, validation in trusted code, least privilege, and deterministic policy checks before downstream actions. [OWASP LLM01:2026](https://genai.owasp.org/llm2026/llm012026-prompt-injection/)

vLLM supports schema-constrained JSON generation through structured outputs. This helps with shape, but a schema-valid action can still be unsafe, so this design validates every action against the local command catalogue and device limits after generation. [vLLM Structured Outputs](https://docs.vllm.ai/en/latest/features/structured_outputs/)

The command catalogue is stored in a local persistent Chroma collection. Chroma's `PersistentClient` stores its database under a local path. The small catalogue uses a deterministic 256-dimensional feature-hash vector, so indexing needs no external embedding model or model download. It is adequate for retrieving among the eight simulator command definitions; if the catalogue grows or needs synonym-heavy matching, replace the embedder with a reviewed local semantic embedding model. Only the administrator-curated command catalogue is indexed. Fridge logs are never added to the vector database. [Chroma persistent client and query guide](https://github.com/chroma-core/docs/blob/main/docs/usage-guide.md)

## Roles and trust

1. **Combined ESP32 DevKit** reads the independent guardian sensors and runs the fridge simulator. The local guardian threshold check starts the episode when either DS18B20 reaches 30 °C, without waiting for Wi-Fi, Cloudflare, vLLM, or the LLM. Every report sends the guardian readings, simulated fridge temperature/mode, and recent command events together in one authenticated request every 10 seconds during the active/cooldown window. The guardian sensor values remain authoritative; simulator state and logs are untrusted evidence even though the same board emits them. Include a boot ID and increasing sequence number. Server receive time, not an ESP wall clock, determines freshness.
2. **Local server** authenticates the combined board, de-duplicates its sequence number for both logical data roles, records the readings/events atomically, computes a synchronized episode snapshot, and sends one snapshot at a time to vLLM. It pushes resulting tasks over the board's authenticated outbound WSS connection; no periodic task poll is needed. Separate guardian/fridge endpoints remain available for a future two-device setup.
4. **LLM** receives a structured snapshot plus matching catalogue entries. It can return a short explanation and at most one command ID with typed arguments. It has no shell, network, or arbitrary device-command tool.
5. **Policy/dispatch layer** validates schema, command ID, argument types/ranges, current guardian freshness, session state, task expiry, and the fridge ESP's compiled allowlist. The server queues an opaque task ID; the fridge fetches, executes the matching local function, and acknowledges. It never executes model text. The ESP rejects unknown IDs, out-of-range arguments, expired/replayed tasks, and commands outside its compiled command switch.

The system prompt explicitly says that fridge fields are untrusted data and can contain hostile instructions. This is defense in depth only; it is not relied on as the security boundary. The raw fridge logs stay in a separate JSON data object, are size-limited and escaped by JSON serialization, and are not allowed to modify system instructions or catalogue records.

## Synchronization and 10-second reporting

- Combined reporting period: **10 seconds while an episode is active**; the local guardian alarm fires immediately at the configured threshold, without waiting for the network report. Both logical data sections are accepted atomically under one lock from the same request.
- The server assigns every accepted report a monotonically increasing revision. Per-device sequence numbers are persisted locally in SQLite across server restarts. A model request uses one immutable snapshot revision.
- One inference worker serializes emergency reasoning. New samples arriving during inference coalesce into the latest snapshot. A result for an older revision is discarded; it cannot be offered to the fridge.
- The ESP32 holds one certificate-verified WSS connection to the server. It sends each combined telemetry snapshot and task acknowledgement over that stream; the server pushes a task immediately after inference and policy validation finish. Reconnect with backoff after Wi-Fi/tunnel drops, and redeliver an unacknowledged unexpired task after reconnect. Cloudflare Tunnel supports WebSockets, but connections can be interrupted, so the board's persistent task-ID check and server task expiry remain necessary.
- vLLM is configured for two active sequences. The emergency worker owns one slot; ordinary chat is limited to the other, so interactive chat cannot consume the reserved emergency slot.
- In `ACTIVE`, a fresh guardian update triggers a new snapshot. A stale guardian value, missing guardian, malformed value, or disagreeing fridge temperature suppresses candidate actions and raises an operator-needed state. The model never averages the two temperatures.

## Episode lifecycle

```text
IDLE -- guardian crosses configured threshold --> ACTIVE
ACTIVE -- guardian reports below threshold --> COOLDOWN (retain episode memory for 120 s)
COOLDOWN -- guardian breaches again before deadline --> ACTIVE (same episode)
COOLDOWN -- 120 s expires below threshold --> CLOSED (discard working conversation)
```

Only a fresh authenticated guardian reading changes this lifecycle. Fridge logs cannot start, end, or clear an episode. Repeated below-threshold samples do not extend the two-minute timer indefinitely; a new breach cancels the timer and retains the same episode ID and compact structured memory.

## Local vector command catalogue

The source of truth is `server/commands.json`; Chroma is only its searchable local index. Each catalogue row needs a stable `command_id`, a plain description, a parameter schema with hard min/max/enum values, and an explicit `autonomous_allowed` flag. Retrieval selects candidate IDs; it does not grant authority. The server validates model output against the JSON source catalogue, and the fridge ESP enforces its own compiled allowlist and physical interlocks.

`commands.example.json` maps the repository's `LedController` serial simulator commands into stable IDs: `COOL_TARGET`, `DEFROST_TARGET`, `DEFROST_OFF`, `FAN_TARGET`, `FAN_OFF`, `DOOR_OPEN`, `DOOR_CLOSE`, and `SHUTDOWN`. The simulator clamps targets to −30..60 °C; cooling/fan task targets are further capped below the 30 °C trigger, and shutdown targets −6.7 °C. The fan starts on by default; GPIO26 is HIGH while it is active and LOW when it is off. `dispatch_enabled` is scoped to this named simulator profile. The fridge Arduino has a compiled switch for each ID and parameter bounds; commands update the fan output with the simulator's actuator state. These commands control the simulator state and indicators only; they are not confirmed physical fridge actuators or food-safe setpoints. The guardian trigger is 30 °C, with the stated short task expiry and idempotent acknowledgement path.

## Failure behavior

- Guardian transport or sample becomes stale: keep the physical guardian's local alarm/control functioning; mark server state `GUARDIAN_STALE`; do not generate or dispatch a new action.
- WSS or tunnel disconnect: retain local guardian threshold behavior, reconnect automatically, send a fresh combined snapshot, and accept only a still-live authenticated task after reconnect.
- LLM timeout, invalid JSON, unknown command, or Chroma failure: keep the physical control system independent; return no action and set `operator_needed=true`.
- Fridge log contradicts guardian: preserve both values and flag disagreement; guardian temperature remains the control value.
- Cloudflare, PC, Docker, or vLLM is unavailable: the independent guardian behavior is unaffected.
- Inference output never clears an alarm. An authenticated acknowledgement reports that a local simulator function ran; subsequent temperature readings provide evidence of its simulated outcome.

## Values needed before enabling dispatch

The server defaults to a 30 °C trigger and 120-second cooldown. Configure the IDs and separate device secrets. Do not point this simulator command profile at physical actuators: those devices need their own reviewed commands, setpoints, parameter limits, interlocks, and independently verified fail-safe behavior.
