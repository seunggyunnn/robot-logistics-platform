"""SIM-003: load, drive, await a matching receipt, and return to the dock."""

import argparse
import fcntl
import json
import math
import re
import socket
import tempfile
import time
from pathlib import Path
from xml.etree import ElementTree

from robodk import robomath
from robodk.robolink import ITEM_TYPE_FRAME, ITEM_TYPE_OBJECT, RUNMODE_SIMULATE, Robolink

from loading_cell import LoadingWorkcell, WAFFLE_PATH, pose_at
from so101_model import ROOT, assert_pose, origin_pose
from so101_pick_place import COLORS, PREFIX, PickPlaceWorkcell, add_box


STATION_PATH = ROOT / "stations" / "logistics_delivery_cell.rdk"
CONFIG_PATH = ROOT / "config" / "delivery_cell.json"
STATE_PARAM = "RLP_SIM_DELIVERY_STATE"


def yaw_of(pose):
    return math.degrees(math.atan2(pose[1, 0], pose[0, 0]))


def angle_difference(start, end):
    return (end - start + 180) % 360 - 180


def wheel_origins():
    """Resolve wheel mesh poses in the Waffle footprint at zero wheel angle."""
    urdf = ElementTree.parse(WAFFLE_PATH / "urdf" / "turtlebot3_waffle.urdf").getroot()
    joints = {item.get("name").removeprefix("${namespace}"): item
              for item in urdf.findall("joint")}
    links = {item.get("name").removeprefix("${namespace}"): item
             for item in urdf.findall("link")}
    base = origin_pose(joints["base_joint"].find("origin"))
    return [
        base * origin_pose(joints[f"wheel_{side}_joint"].find("origin"))
        * origin_pose(links[f"wheel_{side}_link"].find("visual/origin"))
        for side in ("left", "right")
    ]


class DeliveryWorkcell(LoadingWorkcell):
    station_name = "Logistics Delivery Cell"
    station_path = STATION_PATH

    def __init__(self, rdk, robot_file=None):
        super().__init__(rdk, robot_file)
        self.delivery = json.loads(CONFIG_PATH.read_text())
        if self.delivery["mode"] != "SIM":
            raise ValueError("Delivery cell requires SIM configuration")
        self.config["table"].update(self.delivery["floor_override"])
        self.wheel_origins = wheel_origins()
        self.state = {}

    def route(self):
        config = self.loading["waffle"]
        x, y, _ = config["dock_xyz_mm"]
        return [(x, y, config["dock_yaw_deg"]), *self.delivery["route_xy_yaw_mm_deg"]]

    def goal_pose(self):
        x, y, yaw = self.route()[-1]
        return pose_at([x, y, self.loading["waffle"]["dock_xyz_mm"][2]], yaw)

    def build_scene(self, station):
        super().build_scene(station)
        self.add_kiosk(station)
        self.add_route_markings(station)
        self.connect_wheels()
        self.validate_route()
        self.initialize_state()

    def add_kiosk(self, station):
        config = self.delivery["kiosk"]
        floor = self.config["table"]["surface_z_mm"]
        self.goal = self.add_frame(station, config["id"], self.goal_pose())
        cabinet = config["cabinet_size_mm"]
        add_box(
            self.rdk, station, "Kiosk cabinet", cabinet,
            robomath.transl(*config["cabinet_center_xy_mm"], floor + cabinet[2] / 2),
            [0.35, 0.39, 0.45, 1],
        )
        panel = config["panel_size_mm"]
        x, y, z = config["panel_center_xyz_mm"]
        add_box(
            self.rdk, station, "Kiosk panel", panel,
            robomath.transl(x, y, z), [0.17, 0.19, 0.23, 1],
        )
        self.screen = add_box(
            self.rdk, station, "Kiosk screen", (panel[0] - 16, 3, panel[2] - 18),
            robomath.transl(x, y + panel[1] / 2 + 1.5, z),
            [0.12, 0.31, 0.58, 1],
        )
        self.receipt_tray = self.add_frame(
            station, "Kiosk receipt tray", robomath.transl(config["receipt_center_xyz_mm"])
        )
        size = config["receipt_tray_size_mm"]
        add_box(
            self.rdk, self.receipt_tray, "Kiosk receipt surface", size,
            robomath.transl(0, 0, -size[2] / 2), [0.20, 0.62, 0.72, 1],
        )
        assert_pose(self.goal.PoseAbs(), self.goal_pose(), "kiosk goal")

    def add_route_markings(self, station):
        z = self.config["table"]["surface_z_mm"] + 0.5
        for index, (start, end) in enumerate(zip(self.route(), self.route()[1:])):
            distance = math.dist(start[:2], end[:2])
            if distance == 0:
                continue
            x, y = [(a + b) / 2 for a, b in zip(start[:2], end[:2])]
            add_box(
                self.rdk, station, f"Driving route {index + 1}",
                (distance, 7, 1), pose_at([x, y, z], start[2]), [0.15, 0.55, 0.62, 1],
            )

    def connect_wheels(self):
        objects = {item.Name(): item for item in self.rdk.ItemList(ITEM_TYPE_OBJECT)}
        self.wheels = [objects[PREFIX + f"Waffle wheel_{side}_link"] for side in ("left", "right")]
        if any(wheel.Parent() != self.dock for wheel in self.wheels):
            raise RuntimeError("Waffle wheels must be attached to the vehicle")

    def connect(self):
        super().connect()
        frames = {item.Name(): item for item in self.rdk.ItemList(ITEM_TYPE_FRAME)}
        objects = {item.Name(): item for item in self.rdk.ItemList(ITEM_TYPE_OBJECT)}
        self.goal = frames[PREFIX + self.delivery["kiosk"]["id"]]
        self.receipt_tray = frames[PREFIX + "Kiosk receipt tray"]
        self.screen = objects[PREFIX + "Kiosk screen"]
        self.connect_wheels()
        raw = self.rdk.getParam(STATE_PARAM)
        if not isinstance(raw, str):
            raise RuntimeError("Delivery state missing; open the saved delivery station")
        self.state = json.loads(raw)

    def initialize_state(self):
        self.state = {
            "state": "IDLE", "order_id": "", "color": "", "wheel_angles_rad": [0.0, 0.0],
            "history": [],
        }
        self.set_vehicle_pose(self.route()[0])
        self.transition("IDLE")

    def transition(self, state):
        self.state["state"] = state
        pose = self.dock.PoseAbs()
        event = {
            "seq": len(self.state["history"]),
            "state": state,
            "xy_mm": [round(v, 2) for v in pose.Pos()[:2]],
            "yaw_deg": round(yaw_of(pose), 2),
        }
        self.state["history"].append(event)
        self.rdk.setParam(STATE_PARAM, json.dumps(self.state))
        color = {
            "WAIT_RECEIPT": [0.12, 0.68, 0.27, 1], "ERROR": [0.85, 0.14, 0.15, 1],
            "COMPLETED": [0.15, 0.62, 0.64, 1],
        }.get(state, [0.12, 0.31, 0.58, 1])
        self.screen.setColor(color)
        print(f"{self.state['order_id'] or '-'} {self.state['color'] or '-'} {event}")

    def reset(self):
        super().reset()
        self.initialize_state()

    def segment_steps(self, start, end):
        """Sample straight driving or in-place rotation, including signed travel."""
        distance = math.dist(start[:2], end[:2])
        angle = angle_difference(start[2], end[2])
        if distance > 1e-6 and abs(angle) > 1e-6:
            raise ValueError("Route segment must drive straight or rotate in place")
        heading = math.radians(start[2])
        dx, dy = end[0] - start[0], end[1] - start[1]
        travel = dx * math.cos(heading) + dy * math.sin(heading)
        if abs(abs(travel) - distance) > 1e-6:
            raise ValueError("Differential-drive route requires heading-aligned travel")
        count = max(1, math.ceil(distance / self.delivery["linear_step_mm"]),
                    math.ceil(abs(angle) / self.delivery["turn_step_deg"]))
        for step in range(1, count + 1):
            fraction = step / count
            pose = (start[0] + dx * fraction, start[1] + dy * fraction,
                    start[2] + angle * fraction)
            yield pose, travel / count, math.radians(angle / count)

    def check_footprint(self, pose):
        """Conservative 2D footprint checks against the configured floor and obstacles."""
        x0, x1, y0, y1 = self.delivery["vehicle_footprint_xxyy_mm"]
        x, y, yaw = pose
        c, s = math.cos(math.radians(yaw)), math.sin(math.radians(yaw))
        corners = [(x + c * a - s * b, y + s * a + c * b)
                   for a in (x0, x1) for b in (y0, y1)]
        xmin, xmax = min(v[0] for v in corners), max(v[0] for v in corners)
        ymin, ymax = min(v[1] for v in corners), max(v[1] for v in corners)
        floor = self.config["table"]
        cx, cy = floor["center_xy_mm"]
        half_x, half_y = [value / 2 for value in floor["size_xy_mm"]]
        if not (cx - half_x <= xmin <= xmax <= cx + half_x
                and cy - half_y <= ymin <= ymax <= cy + half_y):
            raise ValueError(f"Vehicle footprint outside virtual floor: {pose}")
        lx0, ly0, lx1, ly1 = self.delivery["loading_reserved_xyxy_mm"]
        if xmin <= lx1 and xmax >= lx0 and ymin <= ly1 and ymax >= ly0:
            raise ValueError(f"Vehicle enters the reserved equipment zone: {pose}")
        kx0, ky0, kx1, ky1 = self.delivery["kiosk"]["reserved_xyxy_mm"]
        if xmin <= kx1 and xmax >= kx0 and ymin <= ky1 and ymax >= ky0:
            raise ValueError(f"Vehicle footprint enters the kiosk zone: {pose}")

    def validate_route(self):
        route = self.route()
        self.check_footprint(route[0])
        for start, end in zip(route, route[1:]):
            for pose, _, _ in self.segment_steps(start, end):
                self.check_footprint(pose)
        assert_pose(self.goal.PoseAbs(), self.goal_pose(), "configured kiosk goal")

    def set_vehicle_pose(self, pose):
        x, y, yaw = pose
        z = self.loading["waffle"]["dock_xyz_mm"][2]
        self.dock.setPoseAbs(pose_at([x, y, z], yaw))
        self.rdk.setPoses(self.wheels, [
            origin * robomath.roty(angle)
            for origin, angle in zip(self.wheel_origins, self.state["wheel_angles_rad"])
        ])

    def assert_vehicle_pose(self, pose):
        x, y, yaw = pose
        z = self.loading["waffle"]["dock_xyz_mm"][2]
        assert_pose(self.dock.PoseAbs(), pose_at([x, y, z], yaw), "vehicle pose")

    def assert_payload(self, block):
        if block.Parent() != self.tray:
            raise RuntimeError("Payload no longer attached to loading tray")
        relative = robomath.Mat(self.state["payload_relative"])
        assert_pose(block.PoseAbs(), self.tray.PoseAbs() * relative, "payload pose")

    def assert_other_blocks(self):
        for color, block in self.blocks.items():
            if color != self.state["color"]:
                if block.Parent() != self.stock:
                    raise AssertionError(f"Non-target block moved: {color}")
                assert_pose(block.PoseAbs(), self.source_pose(color), color)

    def drive(self, route, fast, block=None):
        self.assert_vehicle_pose(route[0])
        if block is not None:
            self.assert_payload(block)
        radius = self.delivery["wheel_radius_mm"]
        half_track = self.delivery["wheel_track_mm"] / 2
        for start, end in zip(route, route[1:]):
            for pose, travel, angle in self.segment_steps(start, end):
                self.check_footprint(pose)
                self.state["wheel_angles_rad"][0] += (travel - half_track * angle) / radius
                self.state["wheel_angles_rad"][1] += (travel + half_track * angle) / radius
                self.set_vehicle_pose(pose)
                if not fast:
                    time.sleep(self.delivery["step_delay_s"])
            self.assert_vehicle_pose(end)
            if block is not None:
                self.assert_payload(block)
            print(f"{self.state['order_id']} waypoint {end}")

    def dispatch(self, color, order_id, fast=False):
        if color not in COLORS or re.fullmatch(r"[A-Za-z0-9_-]{1,64}", order_id) is None:
            raise ValueError("Invalid color or order ID")
        if self.state["state"] != "IDLE":
            raise RuntimeError("Previous delivery must finish or be explicitly reset")
        self.validate_route()
        self.validate_start()
        self.ensure_dock_ready()
        self.state.update(order_id=order_id, color=color)
        try:
            self.transition("PICKING")
            PickPlaceWorkcell.run(self, color, fast)
            self.transition("TRANSFERRING")
            self.transfer(color, fast)
            self.transition("WAIT_DOCK")
            self.ensure_dock_ready()
            self.transition("LOADING")
            self.load(color, fast)
            block = self.blocks[color]
            if block.Parent() != self.tray:
                raise RuntimeError("Loading not confirmed")
            self.state["payload_relative"] = (self.tray.PoseAbs().inv() * block.PoseAbs()).rows
            self.transition("DELIVERING")
            self.drive(self.route(), fast, block)
            assert_pose(self.dock.PoseAbs(), self.goal.PoseAbs(), "kiosk arrival")
            self.assert_other_blocks()
            self.transition("WAIT_RECEIPT")
        except (Exception, KeyboardInterrupt) as error:
            self.state["error"] = str(error) or type(error).__name__
            self.transition("ERROR")
            raise

    def receive(self, order_id, fast=False):
        if self.state["state"] != "WAIT_RECEIPT" or self.state["order_id"] != order_id:
            raise RuntimeError("Receipt rejected: no matching waiting order")
        self.validate_route()
        self.assert_vehicle_pose(self.route()[-1])
        block = self.blocks[self.state["color"]]
        self.assert_payload(block)
        try:
            block.setParentStatic(self.receipt_tray)
            received_pose = self.receipt_tray.PoseAbs() * robomath.transl(
                0, 0, self.config["block_size_mm"] / 2
            )
            block.setPoseAbs(received_pose)
            if block.Parent() != self.receipt_tray:
                raise RuntimeError("Receipt tray attachment failed")
            assert_pose(block.PoseAbs(), received_pose, "simulated customer receipt")
            self.transition("RETURNING")
            self.drive(list(reversed(self.route())), fast)
            assert_pose(self.dock.PoseAbs(), self.dock_pose(), "loading station return")
            if block.Parent() != self.receipt_tray:
                raise RuntimeError("Received block unexpectedly moved")
            assert_pose(block.PoseAbs(), received_pose, "received block remains at kiosk")
            self.assert_other_blocks()
            self.transition("COMPLETED")
        except (Exception, KeyboardInterrupt) as error:
            self.state["error"] = str(error) or type(error).__name__
            self.transition("ERROR")
            raise

    def verify(self):
        for color in COLORS:
            self.reset()
            order_id = f"O-SIM-{color}"
            try:
                self.receive(order_id, fast=True)
            except RuntimeError:
                print("PASS receipt before arrival blocked")
            else:
                raise AssertionError("Receipt accepted before arrival")
            self.dispatch(color, order_id, fast=True)
            before = self.dock.PoseAbs()
            payload = self.blocks[color].PoseAbs()
            time.sleep(1)
            for command in (
                lambda: self.receive("WRONG", fast=True),
                lambda: self.dispatch("GREEN", "OTHER", fast=True),
            ):
                try:
                    command()
                except RuntimeError:
                    pass
                else:
                    raise AssertionError("Unexpected order or receipt accepted")
            assert_pose(self.dock.PoseAbs(), before, "waiting vehicle remains stopped")
            assert_pose(self.blocks[color].PoseAbs(), payload, "waiting payload unchanged")
            if self.state["state"] != "WAIT_RECEIPT":
                raise AssertionError("Invalid request changed waiting state")
            print("PASS wait, wrong receipt, and duplicate dispatch blocked")
            self.receive(order_id, fast=True)
            try:
                self.receive(order_id, fast=True)
            except RuntimeError:
                print("PASS duplicate receipt blocked")
            else:
                raise AssertionError("Duplicate receipt accepted")
            assert_pose(self.dock.PoseAbs(), self.dock_pose(), "dock return")
            if any(abs(angle) > 1e-6 for angle in self.state["wheel_angles_rad"]):
                raise AssertionError("Reverse route wheel rotation mismatch")
            for wheel, origin in zip(self.wheels, self.wheel_origins):
                assert_pose(wheel.Pose(), origin, "wheel return")
            expected = [
                "IDLE", "PICKING", "TRANSFERRING", "WAIT_DOCK", "LOADING",
                "DELIVERING", "WAIT_RECEIPT", "RETURNING", "COMPLETED",
            ]
            if [event["state"] for event in self.state["history"]] != expected:
                raise AssertionError("Unexpected state history")
            print(f"PASS {color} complete delivery and return")
        self.reset()


def execute(args):
    with socket.create_connection(("127.0.0.1", 20500), timeout=2):
        pass
    rdk = Robolink(robodk_ip="127.0.0.1", port=20500)
    try:
        if rdk.RunMode() != RUNMODE_SIMULATE:
            raise RuntimeError("RoboDK must be in simulation mode")
        cell = DeliveryWorkcell(rdk, getattr(args, "robot_file", None))
        if args.command == "build":
            cell.build(args.output.resolve())
        else:
            cell.connect()
            if args.command == "dispatch":
                cell.dispatch(args.color, args.order_id, args.fast)
            elif args.command == "receive":
                cell.receive(args.order_id, args.fast)
            elif args.command == "status":
                print(json.dumps(cell.state, indent=2))
            elif args.command == "reset":
                cell.reset()
            else:
                cell.verify()
    finally:
        rdk.Disconnect()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    build = commands.add_parser("build")
    build.add_argument("--robot-file", type=Path, required=True)
    build.add_argument("--output", type=Path, default=STATION_PATH)
    dispatch = commands.add_parser("dispatch")
    dispatch.add_argument("color", choices=COLORS)
    dispatch.add_argument("order_id")
    dispatch.add_argument("--fast", action="store_true")
    receive = commands.add_parser("receive")
    receive.add_argument("order_id")
    receive.add_argument("--fast", action="store_true")
    commands.add_parser("status")
    commands.add_parser("reset")
    commands.add_parser("verify")
    args = parser.parse_args()
    if args.command == "status":
        execute(args)
        return
    # A second CLI process must not modify the same active delivery while moving.
    lock_path = Path(tempfile.gettempdir()) / "rlp-robodk-delivery-20500.lock"
    with lock_path.open("a") as lock:
        try:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            raise RuntimeError("Another delivery command is active") from None
        execute(args)


if __name__ == "__main__":
    main()
