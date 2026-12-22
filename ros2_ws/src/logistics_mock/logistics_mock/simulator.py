"""Pure Python state simulator for logistics_mock without ROS 2 or hardware dependencies."""

from dataclasses import dataclass
import math
import re
import threading
from typing import Dict, Set, Tuple

VALID_COLORS = ("RED", "GREEN", "BLUE")
VALID_SCENARIOS = (
    "normal",
    "pick_arm_not_clear",
    "dock_loss_during_load",
    "pick_reject",
    "vision_wrong_color",
    "pick_timeout",
)
ID_RE = re.compile(r"^[A-Za-z0-9_-]{1,64}$")


@dataclass
class MockConfig:
    """Configuration for simulated equipment timings, geometry, and fault scenario."""

    scenario: str = "normal"
    pick_duration_sec: float = 0.2
    transfer_duration_sec: float = 0.2
    load_duration_sec: float = 0.2
    deliver_duration_sec: float = 0.3
    return_duration_sec: float = 0.3
    vision_frame_id: str = "workcell"
    loading_station_xy: Tuple[float, float] = (0.0, 0.0)
    dock_tolerance_m: float = 0.25


class MockSimulator:
    """Thread-safe deterministic mock state for SO-ARM, Conveyor, Dobot, Nav2, and Vision."""

    def __init__(self, config: MockConfig | None = None) -> None:
        self._config = config or MockConfig()
        if self._config.scenario not in VALID_SCENARIOS:
            raise ValueError(f"Unsupported mock scenario: {self._config.scenario}")
        self._lock = threading.Lock()
        self._active_actions: Set[str] = set()
        self._last_order_id = ""
        self._block_detected = False
        self._block_color = ""
        self._block_in_pick_zone = False
        self._block_position_valid = False
        self._dock_pose_valid = True
        self._dock_aligned = True
        self._robot_stopped = True

    @property
    def config(self) -> MockConfig:
        return self._config

    def validate_device_goal(self, server_name: str, order_id: str, color: str) -> Tuple[bool, str]:
        """Validate a device action goal and reserve the server slot if accepted."""
        if not isinstance(order_id, str) or not ID_RE.match(order_id):
            return False, "Invalid order_id"
        if color not in VALID_COLORS:
            return False, f"Invalid color: {color}"
        with self._lock:
            if server_name == "so_arm" and self._config.scenario == "pick_reject":
                return False, "Mock scenario pick_reject rejected SO-ARM goal"
            if server_name in self._active_actions:
                return False, f"Server {server_name} is busy"
            self._active_actions.add(server_name)
            self._last_order_id = order_id
        return True, ""

    def validate_nav_goal(self, frame_id: str) -> Tuple[bool, str]:
        """Validate a Nav2 NavigateToPose goal and reserve the nav2 server slot."""
        if frame_id != "map":
            return False, f"Invalid nav frame_id: {frame_id}"
        with self._lock:
            if "nav2" in self._active_actions:
                return False, "Server nav2 is busy"
            self._active_actions.add("nav2")
        return True, ""

    def release_action(self, server_name: str) -> None:
        """Release a previously reserved action server slot."""
        with self._lock:
            self._active_actions.discard(server_name)

    def complete_pick(self, order_id: str, color: str, canceled: bool) -> Tuple[str, str, bool, bool]:
        """Finish SO-ARM PickAndPlace and return (error_code, message, block_placed, arm_clear)."""
        del order_id, color
        if canceled:
            return "CANCELED", "SO-ARM 모의 작업이 취소되었습니다.", False, False
        if self._config.scenario == "pick_arm_not_clear":
            return "OK", "모의 팔 이탈 미확인", True, False
        return "OK", "", True, True

    def complete_transfer(
        self, order_id: str, color: str, canceled: bool
    ) -> Tuple[str, str, bool, bool]:
        """Finish Conveyor Transfer and update vision block state."""
        del order_id
        if canceled:
            return "CANCELED", "컨베이어 모의 작업이 취소되었습니다.", False, False
        with self._lock:
            self._block_detected = True
            self._block_in_pick_zone = True
            self._block_position_valid = True
            if self._config.scenario == "vision_wrong_color":
                self._block_color = "BLUE" if color != "BLUE" else "RED"
            else:
                self._block_color = color
        return "OK", "", True, True

    def trigger_dock_loss(self) -> None:
        """Simulate TurtleBot3 losing alignment/stop state during loading."""
        with self._lock:
            self._dock_pose_valid = False
            self._dock_aligned = False
            self._robot_stopped = False

    def complete_load(self, order_id: str, color: str, canceled: bool) -> Tuple[str, str, bool, bool]:
        """Finish Dobot Load and clear block from pickup zone when succeeded."""
        del order_id, color
        if canceled:
            return "CANCELED", "두봇 모의 적재 작업이 취소되었습니다.", False, False
        with self._lock:
            self._block_detected = False
            self._block_color = ""
            self._block_in_pick_zone = False
            self._block_position_valid = False
        return "OK", "", True, True

    def start_navigate(self) -> None:
        """Mark TurtleBot3 as departed from loading dock."""
        with self._lock:
            self._dock_pose_valid = False
            self._dock_aligned = False
            self._robot_stopped = False

    def complete_navigate(self, x: float, y: float, canceled: bool) -> bool:
        """Update robot pose/stop state when NavigateToPose finishes; returns True if succeeded."""
        with self._lock:
            if canceled:
                self._robot_stopped = True
                return False
            lx, ly = self._config.loading_station_xy
            at_loading = math.hypot(x - lx, y - ly) <= self._config.dock_tolerance_m
            self._dock_pose_valid = at_loading
            self._dock_aligned = at_loading
            self._robot_stopped = True
        return True

    def vision_snapshot(self) -> Dict[str, object]:
        """Return a consistent snapshot of VisionStatus fields."""
        with self._lock:
            return {
                "frame_id": self._config.vision_frame_id,
                "block_detected": self._block_detected,
                "color": self._block_color,
                "block_in_pick_zone": self._block_in_pick_zone,
                "block_position_valid": self._block_position_valid,
                "dock_pose_valid": self._dock_pose_valid,
                "dock_aligned": self._dock_aligned,
                "robot_stopped": self._robot_stopped,
            }
