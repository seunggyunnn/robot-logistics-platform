"""Run the SIM-002 conveyor and Dobot loading cell in RoboDK."""

import argparse
import json
import math
import socket
import struct
import tempfile
import time
from pathlib import Path
from xml.etree import ElementTree

from robodk import robomath
from robodk.robolink import (
    ITEM_TYPE_FRAME,
    ITEM_TYPE_OBJECT,
    ITEM_TYPE_ROBOT,
    ITEM_TYPE_TOOL,
    RUNMODE_SIMULATE,
    VISIBLE_ROBOT_ALL_REFS,
    VISIBLE_ROBOT_DEFAULT,
    Robolink,
)

from so101_model import ROOT, assert_pose, origin_pose
from so101_pick_place import COLORS, PREFIX, PickPlaceWorkcell, add_box


STATION_PATH = ROOT / "stations" / "logistics_loading_cell.rdk"
CONFIG_PATH = ROOT / "config" / "loading_cell.json"
WAFFLE_PATH = ROOT / "models" / "turtlebot"


def pose_at(xyz, yaw):
    return robomath.transl(xyz) * robomath.rotz(math.radians(yaw))


def suction_stl(path, length, radius):
    """Create a simple virtual suction stem and cup, in flange-local mm."""
    triangles = []
    for z0, z1, r in ((0, length - 7, 4), (length - 7, length, radius)):
        for i in range(24):
            a, b = 2 * math.pi * i / 24, 2 * math.pi * (i + 1) / 24
            v0 = (r * math.cos(a), r * math.sin(a), z0)
            v1 = (r * math.cos(b), r * math.sin(b), z0)
            v2 = (*v1[:2], z1)
            v3 = (*v0[:2], z1)
            triangles.extend(((v0, v1, v2), (v0, v2, v3), ((0, 0, z0), v1, v0),
                              ((0, 0, z1), v3, v2)))
    with path.open("wb") as stream:
        stream.write(b"Virtual Dobot suction tool".ljust(80, b" "))
        stream.write(struct.pack("<I", len(triangles)))
        for triangle in triangles:
            a, b, c = triangle
            u = [b[i] - a[i] for i in range(3)]
            v = [c[i] - a[i] for i in range(3)]
            normal = robomath.cross(u, v)
            normal = [value / math.sqrt(sum(x * x for x in normal)) for value in normal]
            stream.write(struct.pack("<12fH", *normal, *a, *b, *c, 0))


class LoadingWorkcell(PickPlaceWorkcell):
    station_name = "Logistics Loading Cell"
    station_path = STATION_PATH

    def __init__(self, rdk, robot_file=None):
        super().__init__(rdk)
        self.loading = json.loads(CONFIG_PATH.read_text())
        if self.loading["mode"] != "SIM":
            raise ValueError("Loading cell requires SIM configuration")
        self.config["table"].update(self.loading["table_override"])
        self.robot_file = robot_file
        self.belt_stopped = True
        self.belt_phase = 0.0

    @property
    def dobot_config(self):
        return self.loading["dobot"]

    def dock_pose(self):
        config = self.loading["waffle"]
        return pose_at(config["dock_xyz_mm"], config["dock_yaw_deg"])

    def base_pose(self):
        config = self.dobot_config
        return pose_at(config["base_xyz_mm"], config["base_yaw_deg"])

    def build_scene(self, station):
        super().build_scene(station)
        # The drop pose is computed from the URDF, independently of RoboDK's
        # cached frame transforms while rendering is disabled.
        pickup_pose = (
            robomath.transl(0, -self.loading["conveyor_transfer_mm"], 0)
            * self.drop_pose()
        )
        self.pickup = self.add_frame(
            self.conveyor, "Pickup zone",
            self.conveyor.PoseAbs().inv() * pickup_pose,
        )
        self.add_belt_markers()
        self.add_dobot()
        self.add_waffle(station)
        self.rdk.Render(True)
        assert_pose(self.drop.PoseAbs(), self.drop_pose(), "drop zone setup")
        self.pickup.setPose(self.conveyor.PoseAbs().inv() * pickup_pose)
        assert_pose(self.pickup.PoseAbs(), pickup_pose, "pickup zone setup")
        self.plan_load(self.pickup.PoseAbs())
        # Match the overhead reference photographs: screen right is world -X.
        self.rdk.setViewPose(robomath.rotx(math.radians(25)) * robomath.rotz(math.pi))

    def add_belt_markers(self):
        config = self.config["conveyor"]
        width = config["width_mm"] - 2 * config["rail_width_mm"] - 4
        self.markers = []
        for index in range(12):
            marker = add_box(
                self.rdk, self.conveyor, f"Belt motion marker {index + 1:02d}",
                (width, 2, 0.2), robomath.eye(4), [0.34, 0.37, 0.40, 1],
            )
            self.markers.append(marker)
        self.set_belt_phase(0)

    def set_belt_phase(self, phase):
        length = self.config["conveyor"]["length_mm"]
        usable = length - 2
        poses = [
            robomath.transl(0, -usable / 2 + (index * usable / 12 - phase) % usable, 0.1)
            for index in range(len(self.markers))
        ]
        self.rdk.setPoses(self.markers, poses)
        self.belt_phase = phase

    def add_dobot(self):
        if self.robot_file is None or not self.robot_file.is_file():
            raise FileNotFoundError("Supply the official Dobot-Magician.robot with --robot-file")
        self.robot = self.rdk.AddFile(str(self.robot_file.resolve()))
        if not self.robot.Valid() or self.robot.Type() != ITEM_TYPE_ROBOT:
            raise RuntimeError("Could not import Dobot Magician robot")
        self.robot.setName(PREFIX + "Dobot Magician")
        self.robot.Parent().setName(PREFIX + "Dobot base")
        self.robot.Parent().setPose(self.base_pose())
        self.robot.Parent().setVisible(False)
        config = self.dobot_config
        with tempfile.TemporaryDirectory(prefix="dobot-tool-") as directory:
            file = Path(directory) / "Virtual-Suction.stl"
            suction_stl(file, config["tool_length_mm"], config["cup_radius_mm"])
            self.tool = self.rdk.AddFile(str(file), self.robot)
        if not self.tool.Valid() or self.tool.Type() != ITEM_TYPE_TOOL:
            raise RuntimeError("Could not import suction tool")
        self.tool.setName(PREFIX + "Dobot suction tool")
        self.tool.setColor([0.18, 0.20, 0.23, 1])
        self.tool.setPoseTool(robomath.transl(0, 0, config["tool_length_mm"]))
        self.robot.setPoseTool(self.tool)
        self.robot.setJoints(config["joint_home_deg"])
        self.robot.setVisible(True, VISIBLE_ROBOT_DEFAULT & ~VISIBLE_ROBOT_ALL_REFS)
        self.tool.setVisible(True, 0)

    def add_waffle(self, station):
        config = self.loading["waffle"]
        self.dock = self.add_frame(station, "TurtleBot3 Waffle", self.dock_pose())
        urdf = ElementTree.parse(WAFFLE_PATH / "urdf" / "turtlebot3_waffle.urdf").getroot()
        links = {link.get("name").removeprefix("${namespace}"): link
                 for link in urdf.findall("link")}
        joints = {
            joint.find("child").get("link").removeprefix("${namespace}"): joint
            for joint in urdf.findall("joint")
        }
        poses = {"base_footprint": robomath.eye(4)}
        for link in ("base_link", "wheel_left_link", "wheel_right_link", "base_scan"):
            joint = joints[link]
            parent = joint.find("parent").get("link").removeprefix("${namespace}")
            poses[link] = poses[parent] * origin_pose(joint.find("origin"))
            visual = links[link].find("visual")
            mesh = visual.find("geometry/mesh")
            if mesh.get("scale") != "0.001 0.001 0.001":
                raise ValueError("Unexpected Waffle STL scale")
            path = WAFFLE_PATH / mesh.get("filename").removeprefix(
                "package://turtlebot3_description/"
            )
            obj = self.rdk.AddFile(str(path), self.dock)
            if not obj.Valid():
                raise RuntimeError(f"Failed to import Waffle link {link}")
            obj.setName(PREFIX + "Waffle " + link)
            obj.setPose(poses[link] * origin_pose(visual.find("origin")))
            name = visual.find("material").get("name")
            color = urdf.find(f"material[@name='{name}']/color")
            obj.setColor([float(v) for v in color.get("rgba").split()])
            obj.setVisible(True, 0)
        self.tray = self.add_frame(
            self.dock, "Loading tray",
            robomath.transl(*config["tray_center_xy_mm"], config["tray_surface_z_mm"]),
        )
        size = config["tray_size_mm"]
        add_box(
            self.rdk, self.tray, "Loading tray surface", size,
            robomath.transl(0, 0, -size[2] / 2), [0.20, 0.62, 0.72, 1],
        )

    def connect(self):
        super().connect()
        frames = {item.Name(): item for item in self.rdk.ItemList(ITEM_TYPE_FRAME)}
        objects = {item.Name(): item for item in self.rdk.ItemList(ITEM_TYPE_OBJECT)}
        self.pickup = frames[PREFIX + "Pickup zone"]
        self.dock = frames[PREFIX + "TurtleBot3 Waffle"]
        self.tray = frames[PREFIX + "Loading tray"]
        self.markers = [objects[PREFIX + f"Belt motion marker {i + 1:02d}"] for i in range(12)]
        self.robot = self.rdk.Item(PREFIX + "Dobot Magician", ITEM_TYPE_ROBOT)
        self.tool = self.rdk.Item(PREFIX + "Dobot suction tool", ITEM_TYPE_TOOL)
        if not self.robot.Valid() or not self.tool.Valid():
            raise RuntimeError("Dobot Magician or suction tool missing")

    def reset(self):
        super().reset()
        self.robot.setJoints(self.dobot_config["joint_home_deg"])
        self.dock.setPoseAbs(self.dock_pose())
        self.set_belt_phase(0)
        self.belt_stopped = True

    def transfer(self, color, fast=False):
        self.verify_arm_clear()
        block = self.blocks[color]
        if block.Parent() != self.conveyor:
            raise RuntimeError("Requested block is not on the conveyor")
        assert_pose(block.PoseAbs(), self.drop.PoseAbs(), "conveyor start")
        if not self.belt_stopped:
            raise RuntimeError("Conveyor already moving")
        self.belt_stopped = False
        try:
            start = block.PoseAbs()
            distance = self.loading["conveyor_transfer_mm"]
            steps = self.loading["conveyor_steps"]
            for i in range(1, steps + 1):
                displacement = distance * i / steps
                block.setPoseAbs(robomath.transl(0, -displacement, 0) * start)
                self.set_belt_phase(displacement)
                if not fast:
                    time.sleep(0.04)
        finally:
            self.belt_stopped = True
        assert_pose(block.PoseAbs(), self.pickup.PoseAbs(), "conveyor pickup zone")
        print(f"{color}: CONVEYOR_STOPPED, BLOCK_IN_PICK_ZONE")

    def tcp_pose(self, xyz):
        return pose_at(xyz, self.dobot_config["base_yaw_deg"]) * robomath.roty(math.pi)

    def actual_tcp(self):
        return self.robot.PoseAbs() * self.robot.SolveFK(
            self.robot.Joints(), tool=self.tool.PoseTool()
        )

    def solve(self, xyz, previous, base, tool, limits):
        target = self.tcp_pose(xyz)
        target_flange = base.inv() * target * tool.inv()
        joints = self.robot.SolveIK(target_flange, previous).list()
        low, high = limits
        if len(joints) != 4 or any(
            not math.isfinite(j) or not lower - 1e-5 <= j <= upper + 1e-5
            for j, lower, upper in zip(joints, low, high)
        ):
            raise RuntimeError(f"Dobot target unreachable: {xyz}")
        actual = base * self.robot.SolveFK(joints, tool=tool)
        assert_pose(actual, target, "Dobot inverse kinematics")
        return joints

    @staticmethod
    def line_points(start, end):
        count = max(1, math.ceil(math.dist(start, end) / 10))
        return [
            [a + (b - a) * i / count for a, b in zip(start, end)]
            for i in range(1, count + 1)
        ]

    @staticmethod
    def arc_points(start, end, center):
        """Transfer at constant height without crossing the arm's inner reach."""
        x, y = center[:2]
        r0, r1 = math.hypot(start[0] - x, start[1] - y), math.hypot(end[0] - x, end[1] - y)
        a0, a1 = math.atan2(start[1] - y, start[0] - x), math.atan2(end[1] - y, end[0] - x)
        angle = (a1 - a0 + math.pi) % (2 * math.pi) - math.pi
        count = max(1, math.ceil(max(r0, r1) * abs(angle) / 10))
        points = []
        for index in range(1, count + 1):
            fraction = index / count
            radius = r0 + (r1 - r0) * fraction
            theta = a0 + angle * fraction
            points.append([x + radius * math.cos(theta), y + radius * math.sin(theta), start[2]])
        return points

    def plan_load(self, block_pose):
        size = self.config["block_size_mm"]
        pick = block_pose.Pos()
        pick[2] += size / 2
        place = self.tray.PoseAbs().Pos()
        place[2] += size
        transit_z = self.dobot_config["transit_tcp_z_mm"]
        pick_high, place_high = [*pick[:2], transit_z], [*place[:2], transit_z]
        base, tool = self.robot.PoseAbs(), self.tool.PoseTool()
        lower, upper, _ = self.robot.JointLimits()
        limits = (lower.list(), upper.list())
        points = [
            [pick_high],
            self.line_points(pick_high, pick),
            self.line_points(pick, pick_high),
            self.arc_points(pick_high, place_high, base.Pos()),
            self.line_points(place_high, place),
            self.line_points(place, place_high),
        ]
        previous = self.dobot_config["joint_home_deg"]
        plans = []
        for segment in points:
            plan = []
            for point in segment:
                previous = self.solve(point, previous, base, tool, limits)
                plan.append(previous)
            plans.append(plan)
        return plans, pick, place

    def move_native(self, goal, fast):
        current = self.robot.Joints().list()
        steps = 1 if fast else max(1, math.ceil(max(
            abs(a - b) for a, b in zip(current, goal)
        ) / 4))
        for index in range(1, steps + 1):
            self.robot.setJoints([
                a + (b - a) * index / steps for a, b in zip(current, goal)
            ])
            if not fast:
                time.sleep(0.025)

    def execute_native(self, plan, fast):
        for joints in plan:
            self.ensure_dock_ready()
            self.move_native(joints, fast)

    def ensure_dock_ready(self):
        if not self.belt_stopped:
            raise RuntimeError("Conveyor must be stopped")
        assert_pose(self.dock.PoseAbs(), self.dock_pose(), "stationary aligned dock")
        config = self.loading["waffle"]
        assert_pose(
            self.tray.PoseAbs(),
            self.dock_pose() * robomath.transl(
                *config["tray_center_xy_mm"], config["tray_surface_z_mm"]
            ),
            "loading tray pose",
        )

    def validate_load(self, color):
        self.ensure_dock_ready()
        block = self.blocks[color]
        if block.Parent() != self.conveyor:
            raise RuntimeError("Requested block not on belt")
        assert_pose(block.PoseAbs(), self.pickup.PoseAbs(), "pickup zone")
        if any(item.Parent() == self.tray for item in self.blocks.values()):
            raise RuntimeError("Loading tray occupied")
        if any(abs(actual - goal) > 0.001 for actual, goal in zip(
            self.robot.Joints().list(), self.dobot_config["joint_home_deg"]
        )):
            raise RuntimeError("Dobot must begin at home")
        return block

    def load(self, color, fast=False):
        block = self.validate_load(color)
        plans, pick, place = self.plan_load(block.PoseAbs())
        original = block.PoseAbs()
        marker_poses = [marker.Pose() for marker in self.markers]

        self.execute_native(plans[0], fast)
        self.execute_native(plans[1], fast)
        assert_pose(self.actual_tcp(), self.tcp_pose(pick), "suction contact")
        # RoboDK tool objects are parented at the flange; the TCP is the
        # additional PoseTool offset from that frame.
        assert_pose(self.tool.PoseAbs() * self.tool.PoseTool(), self.actual_tcp(), "tool frame")
        relative = self.tool.PoseAbs().inv() * block.PoseAbs()
        block.setParentStatic(self.tool)
        if block.Parent() != self.tool:
            raise AssertionError("Dobot attachment failed")
        assert_pose(block.PoseAbs(), original, "Dobot attach without teleport")

        self.execute_native(plans[2], fast)
        assert_pose(block.PoseAbs(), self.tool.PoseAbs() * relative, "Dobot lifted block")
        self.execute_native(plans[3], fast)
        self.execute_native(plans[4], fast)
        self.ensure_dock_ready()
        assert_pose(self.actual_tcp(), self.tcp_pose(place), "loading contact")
        expected = robomath.transl([
            destination - source for destination, source in zip(place, pick)
        ]) * original
        assert_pose(block.PoseAbs(), expected, "loading position")
        block.setParentStatic(self.tray)
        if block.Parent() != self.tray:
            raise AssertionError("Dobot release failed")
        self.execute_native(plans[5], fast)
        self.ensure_dock_ready()
        self.move_native(self.dobot_config["joint_home_deg"], fast)
        assert_pose(block.PoseAbs(), expected, "block remains on tray")
        for old, marker in zip(marker_poses, self.markers):
            assert_pose(marker.Pose(), old, "stopped belt marker")
        distance = math.dist(self.actual_tcp().Pos()[:2], self.tray.PoseAbs().Pos()[:2])
        if distance < self.dobot_config["tray_tcp_clearance_mm"]:
            raise AssertionError("Dobot TCP not clear of tray")
        print(f"{color}: BLOCK_LOADED, DOBOT_ARM_CLEAR (TCP {distance:.1f} mm)")

    def run(self, color, fast=False):
        super().run(color, fast)
        self.transfer(color, fast)
        self.load(color, fast)

    def verify(self):
        for color in COLORS:
            self.reset()
            super().run(color, fast=True)
            self.transfer(color, fast=True)
            block = self.blocks[color]
            before = block.PoseAbs()
            self.belt_stopped = False
            try:
                self.validate_load(color)
            except RuntimeError:
                print("PASS moving belt blocked loading")
            else:
                raise AssertionError("Moving belt accepted")
            self.belt_stopped = True
            dock = self.dock.PoseAbs()
            self.dock.setPoseAbs(robomath.transl(10, 0, 0) * dock)
            try:
                self.validate_load(color)
            except AssertionError:
                print("PASS misaligned dock blocked loading")
            else:
                raise AssertionError("Misaligned dock accepted")
            finally:
                self.dock.setPoseAbs(dock)
            assert_pose(block.PoseAbs(), before, "blocked load unchanged")
            self.load(color, fast=True)
            for other in COLORS:
                if other != color:
                    assert_pose(self.blocks[other].PoseAbs(), self.source_pose(other), other)
            print(f"PASS {color} complete virtual loading")
        self.reset()
        print("PASS all colors; scene reset")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    build = commands.add_parser("build")
    build.add_argument("--robot-file", type=Path, required=True)
    build.add_argument("--output", type=Path, default=STATION_PATH)
    run = commands.add_parser("run")
    run.add_argument("color", choices=COLORS)
    run.add_argument("--fast", action="store_true")
    commands.add_parser("reset")
    commands.add_parser("verify")
    args = parser.parse_args()
    with socket.create_connection(("127.0.0.1", 20500), timeout=2):
        pass
    rdk = Robolink(robodk_ip="127.0.0.1", port=20500)
    try:
        if rdk.RunMode() != RUNMODE_SIMULATE:
            raise RuntimeError("RoboDK must be in simulation mode")
        cell = LoadingWorkcell(rdk, getattr(args, "robot_file", None))
        if args.command == "build":
            cell.build(args.output.resolve())
        else:
            cell.connect()
            if args.command == "reset":
                cell.reset()
            elif args.command == "verify":
                cell.verify()
            else:
                cell.run(args.color, args.fast)
    finally:
        rdk.Disconnect()


if __name__ == "__main__":
    main()
