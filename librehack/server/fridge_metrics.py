"""Bounded Prometheus metrics for the simulated fridge and emergency episode."""

from prometheus_client import CONTENT_TYPE_LATEST, CollectorRegistry, Counter, Gauge, generate_latest


COMMAND_IDS = {
    "SET_TEMP", "COOL_TARGET", "DEFROST_TARGET", "DEFROST_OFF", "FAN_TARGET",
    "FAN_OFF", "DOOR_OPEN", "DOOR_CLOSE", "SHUTDOWN", "HELP", "STATUS", "UNKNOWN",
}
RESULTS = {"executed", "rejected", "duplicate_skipped", "other"}
MODES = {"IDLE", "COOLING", "DEFROST", "FAN", "DOOR_OPEN", "SHUTDOWN", "UNKNOWN"}
STATES = {"IDLE", "ACTIVE", "COOLDOWN"}


class FridgeMetrics:
    def __init__(self):
        self.registry = CollectorRegistry()
        self.temperature = Gauge(
            "fridge_temperature_c", "Latest reported fridge and guardian temperatures in Celsius.",
            ["source"], registry=self.registry,
        )
        self.guardian_sensor = Gauge(
            "guardian_sensor_temperature_c", "Latest independent guardian sensor temperature in Celsius.",
            ["sensor"], registry=self.registry,
        )
        self.mode = Gauge(
            "fridge_operating_mode", "One for the latest reported simulator mode, zero otherwise.",
            ["mode"], registry=self.registry,
        )
        self.actuator = Gauge(
            "fridge_simulator_actuator_active", "Latest reported state of simulator actuators.",
            ["actuator"], registry=self.registry,
        )
        self.emergency_state = Gauge(
            "fridge_emergency_state", "One for the current emergency state, zero otherwise.",
            ["state"], registry=self.registry,
        )
        self.episode_active = Gauge(
            "fridge_emergency_episode_active", "Whether an emergency episode is active or in cooldown.",
            registry=self.registry,
        )
        self.recovery_streak = Gauge(
            "fridge_recovery_confirmations", "Consecutive reports meeting the configured recovery condition.",
            registry=self.registry,
        )
        self.telemetry = Counter(
            "fridge_telemetry_reports_total", "Accepted combined ESP32 telemetry reports.",
            registry=self.registry,
        )
        self.device_events = Counter(
            "fridge_device_events_total", "Command and action events reported by the simulator.",
            ["command_id", "result"], registry=self.registry,
        )
        self.server_tasks = Counter(
            "fridge_server_tasks_total", "Server tasks queued, pushed, and acknowledged.",
            ["command_id", "stage"], registry=self.registry,
        )
        self.episode_outcomes = Counter(
            "fridge_emergency_episodes_total", "Emergency episodes recovered or closed without confirmed recovery.",
            ["outcome"], registry=self.registry,
        )
        self.last_report = Gauge(
            "fridge_last_telemetry_unixtime", "Unix timestamp of the latest accepted telemetry report.",
            registry=self.registry,
        )
        for state in STATES:
            self.emergency_state.labels(state).set(1 if state == "IDLE" else 0)
        for mode in MODES:
            self.mode.labels(mode).set(1 if mode == "UNKNOWN" else 0)

    @staticmethod
    def _command(command_id):
        return command_id if command_id in COMMAND_IDS else "UNKNOWN"

    @staticmethod
    def _result(result):
        return result if result in RESULTS else "other"

    def set_emergency_state(self, state, recovery_streak=0):
        state = state if state in STATES else "IDLE"
        for candidate in STATES:
            self.emergency_state.labels(candidate).set(1 if candidate == state else 0)
        self.episode_active.set(0 if state == "IDLE" else 1)
        self.recovery_streak.set(recovery_streak)

    def observe(self, guardian_sensors, guardian_max_c, fridge_temp_c, mode, actuators=None):
        self.telemetry.inc()
        self.last_report.set_to_current_time()
        self.temperature.labels("guardian_max").set(float(guardian_max_c))
        self.temperature.labels("fridge_sim").set(float(fridge_temp_c))
        for index, value in enumerate(guardian_sensors[:8], 1):
            self.guardian_sensor.labels(f"sensor_{index}").set(float(value))
        mode = mode if mode in MODES else "UNKNOWN"
        for candidate in MODES:
            self.mode.labels(candidate).set(1 if candidate == mode else 0)
        actuators = actuators or {}
        for name in ("cooler", "defrost_heater", "fan", "door_open", "shutdown"):
            self.actuator.labels(name).set(1 if actuators.get(name) is True else 0)

    def observe_fridge_only(self, fridge_temp_c, mode, actuators=None):
        """Update fridge gauges during a demo even if guardian sensors are disconnected."""
        self.telemetry.inc()
        self.last_report.set_to_current_time()
        self.temperature.labels("fridge_sim").set(float(fridge_temp_c))
        mode = mode if mode in MODES else "UNKNOWN"
        for candidate in MODES:
            self.mode.labels(candidate).set(1 if candidate == mode else 0)
        actuators = actuators or {}
        for name in ("cooler", "defrost_heater", "fan", "door_open", "shutdown"):
            self.actuator.labels(name).set(1 if actuators.get(name) is True else 0)

    def record_device_event(self, command_id, result):
        self.device_events.labels(self._command(command_id), self._result(result)).inc()

    def record_task(self, command_id, stage):
        stage = stage if stage in {"queued", "pushed", "executed", "rejected", "duplicate_skipped"} else "other"
        self.server_tasks.labels(self._command(command_id), stage).inc()

    def record_outcome(self, outcome):
        outcome = outcome if outcome in {"recovered", "not_recovered"} else "other"
        self.episode_outcomes.labels(outcome).inc()

    def render(self):
        return generate_latest(self.registry), CONTENT_TYPE_LATEST
