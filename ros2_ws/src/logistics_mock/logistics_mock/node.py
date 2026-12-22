"""ROS 2 Humble mock equipment node providing Action servers and VisionStatus."""

import signal
import time
from typing import Callable

from nav2_msgs.action import NavigateToPose
import rclpy
from rclpy.action import ActionServer, CancelResponse, GoalResponse
from rclpy.callback_groups import ReentrantCallbackGroup
from rclpy.executors import MultiThreadedExecutor
from rclpy.node import Node
from rclpy.qos import DurabilityPolicy, HistoryPolicy, QoSProfile, ReliabilityPolicy

from logistics_interfaces.action import Load, PickAndPlace, Transfer
from logistics_interfaces.msg import VisionStatus

from logistics_mock.simulator import MockConfig, MockSimulator


class MockEquipmentNode(Node):
    """Provides ROS 2 v1 mock servers for SO-ARM, Conveyor, Dobot, Nav2, and VisionStatus."""

    def __init__(self) -> None:
        super().__init__("logistics_mock")
        self._cb_group = ReentrantCallbackGroup()

        cfg = MockConfig(
            scenario=str(self.declare_parameter("scenario", "normal").value),
            pick_duration_sec=float(self.declare_parameter("pick_duration_sec", 0.2).value),
            transfer_duration_sec=float(self.declare_parameter("transfer_duration_sec", 0.2).value),
            load_duration_sec=float(self.declare_parameter("load_duration_sec", 0.2).value),
            deliver_duration_sec=float(self.declare_parameter("deliver_duration_sec", 0.3).value),
            return_duration_sec=float(self.declare_parameter("return_duration_sec", 0.3).value),
            vision_frame_id=str(self.declare_parameter("vision_frame_id", "workcell").value),
            loading_station_xy=(
                float(self.declare_parameter("loading_station_x", 0.0).value),
                float(self.declare_parameter("loading_station_y", 0.0).value),
            ),
            dock_tolerance_m=float(self.declare_parameter("dock_tolerance_m", 0.25).value),
        )
        self._vision_rate_hz = max(1.0, float(self.declare_parameter("vision_rate_hz", 10.0).value))
        self._timeout_wait_sec = float(self.declare_parameter("timeout_wait_sec", 35.0).value)
        self._sim = MockSimulator(cfg)

        vision_qos = QoSProfile(
            history=HistoryPolicy.KEEP_LAST,
            depth=1,
            reliability=ReliabilityPolicy.BEST_EFFORT,
            durability=DurabilityPolicy.VOLATILE,
        )
        self._vision_pub = self.create_publisher(VisionStatus, "/logistics/vision/status", vision_qos)
        self._vision_timer = self.create_timer(
            1.0 / self._vision_rate_hz, self._publish_vision, callback_group=self._cb_group
        )

        self._pick_server = ActionServer(
            self,
            PickAndPlace,
            "/logistics/so_arm/pick_and_place",
            execute_callback=self._execute_pick,
            goal_callback=lambda goal: self._accept_device("so_arm", goal.order_id, goal.color),
            cancel_callback=lambda _gh: CancelResponse.ACCEPT,
            callback_group=self._cb_group,
        )
        self._transfer_server = ActionServer(
            self,
            Transfer,
            "/logistics/conveyor/transfer",
            execute_callback=self._execute_transfer,
            goal_callback=lambda goal: self._accept_device("conveyor", goal.order_id, goal.color),
            cancel_callback=lambda _gh: CancelResponse.ACCEPT,
            callback_group=self._cb_group,
        )
        self._load_server = ActionServer(
            self,
            Load,
            "/logistics/dobot/load",
            execute_callback=self._execute_load,
            goal_callback=lambda goal: self._accept_device("dobot", goal.order_id, goal.color),
            cancel_callback=lambda _gh: CancelResponse.ACCEPT,
            callback_group=self._cb_group,
        )
        self._nav_server = ActionServer(
            self,
            NavigateToPose,
            "/navigate_to_pose",
            execute_callback=self._execute_nav,
            goal_callback=self._accept_nav,
            cancel_callback=lambda _gh: CancelResponse.ACCEPT,
            callback_group=self._cb_group,
        )

        self.get_logger().info(
            f"[MOCK] 모의 장비 노드 시작 (scenario={cfg.scenario}, vision_hz={self._vision_rate_hz})"
        )

    def _accept_device(self, server_name: str, order_id: str, color: str) -> GoalResponse:
        ok, reason = self._sim.validate_device_goal(server_name, order_id, color)
        if not ok:
            self.get_logger().warn(f"[MOCK] Goal 거절 device={server_name} order={order_id}: {reason}")
            return GoalResponse.REJECT
        return GoalResponse.ACCEPT

    def _accept_nav(self, goal: NavigateToPose.Goal) -> GoalResponse:
        ok, reason = self._sim.validate_nav_goal(goal.pose.header.frame_id)
        if not ok:
            self.get_logger().warn(f"[MOCK] Nav2 Goal 거절: {reason}")
            return GoalResponse.REJECT
        return GoalResponse.ACCEPT

    def _sleep_until_canceled(
        self,
        goal_handle,
        duration_sec: float,
        on_midpoint: Callable[[], None] | None = None,
    ) -> bool:
        start = time.monotonic()
        midpoint_done = False
        while rclpy.ok():
            if goal_handle.is_cancel_requested:
                return True
            elapsed = time.monotonic() - start
            if on_midpoint is not None and not midpoint_done and elapsed >= duration_sec * 0.3:
                midpoint_done = True
                on_midpoint()
            if elapsed >= duration_sec:
                return False
            time.sleep(min(0.02, max(0.001, duration_sec - elapsed)))
        return True

    def _publish_vision(self) -> None:
        snap = self._sim.vision_snapshot()
        msg = VisionStatus()
        msg.header.stamp = self.get_clock().now().to_msg()
        msg.header.frame_id = str(snap["frame_id"])
        msg.block_detected = bool(snap["block_detected"])
        msg.color = str(snap["color"])
        msg.block_in_pick_zone = bool(snap["block_in_pick_zone"])
        msg.block_position_valid = bool(snap["block_position_valid"])
        if msg.block_position_valid:
            msg.block_position.x = 0.25
            msg.block_position.y = 0.0
            msg.block_position.z = 0.05
        msg.dock_pose_valid = bool(snap["dock_pose_valid"])
        if msg.dock_pose_valid:
            msg.dock_pose.orientation.w = 1.0
        msg.dock_aligned = bool(snap["dock_aligned"])
        msg.robot_stopped = bool(snap["robot_stopped"])
        self._vision_pub.publish(msg)

    def _execute_pick(self, goal_handle) -> PickAndPlace.Result:
        started = time.monotonic()
        order_id = goal_handle.request.order_id
        color = goal_handle.request.color
        try:
            for phase in ("GRASPING", "MOVING", "RETRACTING"):
                goal_handle.publish_feedback(PickAndPlace.Feedback(phase=phase))
                wait_sec = (
                    self._timeout_wait_sec
                    if (self._sim.config.scenario == "pick_timeout" and phase == "GRASPING")
                    else self._sim.config.pick_duration_sec / 3.0
                )
                if self._sleep_until_canceled(goal_handle, wait_sec):
                    code, msg, placed, clear = self._sim.complete_pick(order_id, color, True)
                    goal_handle.canceled()
                    self._log_done("so_arm", order_id, "CANCELED", started)
                    return PickAndPlace.Result(
                        error_code=code, message=msg, block_placed=placed, arm_clear=clear
                    )
            code, msg, placed, clear = self._sim.complete_pick(order_id, color, False)
            goal_handle.succeed()
            self._log_done("so_arm", order_id, f"SUCCEEDED({code})", started)
            return PickAndPlace.Result(
                error_code=code, message=msg, block_placed=placed, arm_clear=clear
            )
        finally:
            self._sim.release_action("so_arm")

    def _execute_transfer(self, goal_handle) -> Transfer.Result:
        started = time.monotonic()
        order_id = goal_handle.request.order_id
        color = goal_handle.request.color
        try:
            for phase in ("STARTING", "MOVING", "STOPPING"):
                goal_handle.publish_feedback(Transfer.Feedback(phase=phase))
                if self._sleep_until_canceled(
                    goal_handle, self._sim.config.transfer_duration_sec / 3.0
                ):
                    code, msg, stopped, in_zone = self._sim.complete_transfer(order_id, color, True)
                    goal_handle.canceled()
                    self._log_done("conveyor", order_id, "CANCELED", started)
                    return Transfer.Result(
                        error_code=code,
                        message=msg,
                        conveyor_stopped=stopped,
                        block_in_pick_zone=in_zone,
                    )
            code, msg, stopped, in_zone = self._sim.complete_transfer(order_id, color, False)
            goal_handle.succeed()
            self._log_done("conveyor", order_id, f"SUCCEEDED({code})", started)
            return Transfer.Result(
                error_code=code,
                message=msg,
                conveyor_stopped=stopped,
                block_in_pick_zone=in_zone,
            )
        finally:
            self._sim.release_action("conveyor")

    def _execute_load(self, goal_handle) -> Load.Result:
        started = time.monotonic()
        order_id = goal_handle.request.order_id
        color = goal_handle.request.color
        try:
            dock_loss = self._sim.config.scenario == "dock_loss_during_load"
            if dock_loss:
                goal_handle.publish_feedback(Load.Feedback(phase="PICKING"))
                canceled = self._sleep_until_canceled(
                    goal_handle,
                    max(1.5, self._sim.config.load_duration_sec),
                    on_midpoint=self._sim.trigger_dock_loss,
                )
            else:
                canceled = False
                for phase in ("PICKING", "LOADING", "RETRACTING"):
                    goal_handle.publish_feedback(Load.Feedback(phase=phase))
                    if self._sleep_until_canceled(
                        goal_handle, self._sim.config.load_duration_sec / 3.0
                    ):
                        canceled = True
                        break
            if canceled:
                code, msg, loaded, clear = self._sim.complete_load(order_id, color, True)
                goal_handle.canceled()
                self._log_done("dobot", order_id, "CANCELED", started)
                return Load.Result(
                    error_code=code, message=msg, block_loaded=loaded, arm_clear=clear
                )
            code, msg, loaded, clear = self._sim.complete_load(order_id, color, False)
            goal_handle.succeed()
            self._log_done("dobot", order_id, f"SUCCEEDED({code})", started)
            return Load.Result(
                error_code=code, message=msg, block_loaded=loaded, arm_clear=clear
            )
        finally:
            self._sim.release_action("dobot")

    def _execute_nav(self, goal_handle) -> NavigateToPose.Result:
        started = time.monotonic()
        pos = goal_handle.request.pose.pose.position
        self._sim.start_navigate()
        try:
            lx, ly = self._sim.config.loading_station_xy
            is_return = (
                (pos.x - lx) ** 2 + (pos.y - ly) ** 2
            ) <= self._sim.config.dock_tolerance_m**2
            duration = (
                self._sim.config.return_duration_sec
                if is_return
                else self._sim.config.deliver_duration_sec
            )
            canceled = self._sleep_until_canceled(goal_handle, duration)
            self._sim.complete_navigate(pos.x, pos.y, canceled)
            if canceled:
                goal_handle.canceled()
                self._log_done("nav2", "-", "CANCELED", started)
                return NavigateToPose.Result()
            goal_handle.succeed()
            self._log_done("nav2", "-", f"SUCCEEDED(x={pos.x:.2f},y={pos.y:.2f})", started)
            return NavigateToPose.Result()
        finally:
            self._sim.release_action("nav2")

    def _log_done(self, device: str, order_id: str, result: str, started: float) -> None:
        elapsed_ms = int((time.monotonic() - started) * 1000)
        self.get_logger().info(
            f"[MOCK] device={device} order={order_id} scenario={self._sim.config.scenario} "
            f"result={result} elapsed_ms={elapsed_ms}"
        )


def main(args=None) -> None:
    rclpy.init(args=args)
    node = MockEquipmentNode()
    executor = MultiThreadedExecutor(num_threads=4)
    executor.add_node(node)

    def _stop_handler(_signum, _frame) -> None:
        if rclpy.ok():
            rclpy.shutdown()

    signal.signal(signal.SIGTERM, _stop_handler)
    try:
        executor.spin()
    except KeyboardInterrupt:
        pass
    finally:
        executor.shutdown()
        node.destroy_node()
        if rclpy.ok():
            rclpy.shutdown()
