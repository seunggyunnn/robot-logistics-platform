"""Build and run the SO-101 color-block pick-and-place workcell in RoboDK."""

import argparse
import json
import math
import socket
import struct
import tempfile
import time
from pathlib import Path

from robodk import robomath
from robodk.robolink import ITEM_TYPE_FRAME, ITEM_TYPE_OBJECT, RUNMODE_SIMULATE, Robolink

from so101_model import ROOT, URDF_PATH, SO101Model, ZERO, assert_pose


CONFIG_PATH = ROOT / "config" / "pick_place.json"
STATION_PATH = ROOT / "stations" / "so101_pick_place.rdk"
STATION_NAME = "SO101 Pick and Place"
PREFIX = "Workcell/"
COLORS = {
    "RED": [0.90, 0.08, 0.10, 1.0],
    "GREEN": [0.08, 0.68, 0.20, 1.0],
    "BLUE": [0.08, 0.25, 0.88, 1.0],
}


def add_box(rdk, parent, name, size, pose, color):
    """Create a solid, outward-wound cuboid centered on its local origin."""
    x, y, z = (value / 2 for value in size)
    vertices = [
        [-x, -y, -z], [x, -y, -z], [x, y, -z], [-x, y, -z],
        [-x, -y, z], [x, -y, z], [x, y, z], [-x, y, z],
    ]
    faces = [
        (0, 3, 2, 1), (4, 5, 6, 7), (0, 1, 5, 4),
        (1, 2, 6, 5), (2, 3, 7, 6), (3, 0, 4, 7),
    ]
    triangles = [
        vertices[index]
        for a, b, c, d in faces
        for index in (a, b, c, a, c, d)
    ]
    item = rdk.AddShape(triangles)
    if not item.Valid():
        raise RuntimeError(f"Failed to create {name}")
    item.setName(PREFIX + name)
    item.setParent(parent)
    item.setPose(pose)
    item.setColor(color)
    item.setVisible(True, 0)
    return item


def mesh_bounds_mm(path):
    """Calculate a conservative local AABB from the original binary STL."""
    data = path.read_bytes()
    lower = [math.inf] * 3
    upper = [-math.inf] * 3
    for triangle in struct.iter_unpack("<12fH", data[84:]):
        for vertex in (triangle[3:6], triangle[6:9], triangle[9:12]):
            for axis, coordinate in enumerate(vertex):
                lower[axis] = min(lower[axis], 1000 * coordinate)
                upper[axis] = max(upper[axis], 1000 * coordinate)
    return lower, upper


class PickPlaceWorkcell:
    station_name = STATION_NAME
    station_path = STATION_PATH

    def __init__(self, rdk):
        self.rdk = rdk
        self.config = json.loads(CONFIG_PATH.read_text())
        if self.config["mode"] != "SIM":
            raise ValueError("This workcell requires SIM configuration")
        self.arm = SO101Model(rdk)
        self.contact = (
            robomath.transl(self.config["grasp_offset_tcp_mm"])
            * robomath.rotx(math.pi)
        )
        self.open_angle = self.config["gripper_open_deg"]
        self.grasp_angle = self.config["gripper_grasp_deg"]
        self.home = (*ZERO[:5], self.open_angle)
        self.joints = self.home
        self.blocks = {}
        self.mesh_bounds = {}

    def joint_target(self, pan, level, gripper):
        return (
            pan, *self.config["vertical_path_deg"][level], 0.0, gripper
        )

    def block_pose(self, pan, level=0):
        joints = self.joint_target(pan, level, self.grasp_angle)
        return self.arm.expected_poses(joints)["gripper_frame_link"] * self.contact

    def source_pose(self, color):
        return self.block_pose(self.config["source_pan_deg"][color])

    def drop_pose(self):
        return self.block_pose(self.config["drop_pan_deg"])

    def surface_z(self):
        return self.drop_pose().Pos()[2] - self.config["block_size_mm"] / 2

    def add_frame(self, parent, name, pose):
        frame = self.rdk.AddFrame(PREFIX + name, parent)
        if not frame.Valid():
            raise RuntimeError(f"Failed to create {name}")
        frame.setPose(pose)
        frame.setVisible(False)
        return frame

    def build(self, output):
        if output.exists():
            raise FileExistsError(f"Station already exists: {output}")
        if any(station.Name() == self.station_name for station in self.rdk.getOpenStations()):
            raise RuntimeError(f"Close the existing {self.station_name} station before rebuilding")
        station = self.rdk.AddStation(self.station_name)
        self.rdk.setActiveStation(station)
        self.rdk.Render(False)
        try:
            with tempfile.TemporaryDirectory(prefix="so101-mesh-") as directory:
                self.arm.add_link(self.arm.root_link, station, Path(directory))
            self.arm.set_joints(self.home)
            self.build_scene(station)
        finally:
            self.rdk.Render(True)
        self.rdk.Command("FitAll")
        self.rdk.Save(str(output), station)
        if not output.is_file() or output.stat().st_size == 0:
            raise RuntimeError(f"RoboDK did not save {output}")
        print(f"Saved {output}")

    def build_scene(self, station):
        config = self.config
        top = self.surface_z()
        table = config["table"]
        floor = table["surface_z_mm"]
        thickness = table["thickness_mm"]
        add_box(
            self.rdk, station, "Table", (*table["size_xy_mm"], thickness),
            robomath.transl(*table["center_xy_mm"], floor - thickness / 2),
            [0.73, 0.76, 0.79, 1],
        )

        self.stock = self.add_frame(station, "Stock", robomath.eye(4))
        stock = config["stock"]
        add_box(
            self.rdk, self.stock, "Stock tray", (*stock["size_xy_mm"], top - floor),
            robomath.transl(*stock["center_xy_mm"], (top + floor) / 2),
            [0.86, 0.88, 0.9, 1],
        )
        size = config["block_size_mm"]
        for color, rgba in COLORS.items():
            self.blocks[color] = add_box(
                self.rdk, self.stock, f"Block {color}", (size,) * 3,
                self.source_pose(color), rgba,
            )

        conveyor = config["conveyor"]
        drop_x, drop_y, _ = self.drop_pose().Pos()
        self.conveyor = self.add_frame(
            station, "Conveyor",
            robomath.transl(drop_x, drop_y + conveyor["drop_to_center_y_mm"], top),
        )
        self.add_conveyor_geometry(conveyor, floor, top)
        self.drop = self.add_frame(
            self.conveyor, "Drop zone",
            self.conveyor.PoseAbs().inv() * self.drop_pose(),
        )

    def add_conveyor_geometry(self, config, floor, top):
        width, length = config["width_mm"], config["length_mm"]
        belt_h = config["belt_thickness_mm"]
        rail_w, rail_h = config["rail_width_mm"], config["rail_height_mm"]
        base_h = top - floor - belt_h
        add_box(
            self.rdk, self.conveyor, "Conveyor chassis", (width, length, base_h),
            robomath.transl(0, 0, -belt_h - base_h / 2),
            [0.42, 0.46, 0.52, 1],
        )
        for index in range(12):
            segment = length / 12
            shade = 0.19 if index % 2 else 0.23
            add_box(
                self.rdk, self.conveyor, f"Belt segment {index + 1:02d}",
                (width - 2 * rail_w, segment, belt_h),
                robomath.transl(0, -length / 2 + (index + 0.5) * segment, -belt_h / 2),
                [shade, shade + 0.025, shade + 0.05, 1],
            )
        for sign, side in ((-1, "left"), (1, "right")):
            add_box(
                self.rdk, self.conveyor, f"Rail {side}", (rail_w, length, rail_h),
                robomath.transl(sign * (width - rail_w) / 2, 0, rail_h / 2),
                [0.55, 0.60, 0.67, 1],
            )

    def connect(self):
        if self.rdk.ActiveStation().Name() != self.station_name:
            raise RuntimeError(f"Open {self.station_path.name} in RoboDK first")
        self.arm.connect_frames()
        frames = {item.Name(): item for item in self.rdk.ItemList(ITEM_TYPE_FRAME)}
        objects = {item.Name(): item for item in self.rdk.ItemList(ITEM_TYPE_OBJECT)}
        self.stock = frames[PREFIX + "Stock"]
        self.conveyor = frames[PREFIX + "Conveyor"]
        self.drop = frames[PREFIX + "Drop zone"]
        self.blocks = {color: objects[PREFIX + "Block " + color] for color in COLORS}
        self.arm_visuals = {
            name: item for name, item in objects.items() if name.startswith("SO101/")
        }
        self.tcp = self.arm.frames["gripper_frame_link"]

    def reset(self):
        """Reset this simulation's blocks and arm to their initial state."""
        self.arm.set_joints(self.home)
        self.joints = self.home
        for color, block in self.blocks.items():
            block.setParentStatic(self.stock)
            block.setPoseAbs(self.source_pose(color))

    def move(self, goal, fast):
        steps = 1 if fast else max(1, math.ceil(
            max(abs(a - b) for a, b in zip(self.joints, goal)) / 4
        ))
        start = self.joints
        for index in range(1, steps + 1):
            fraction = index / steps
            self.arm.set_joints(tuple(
                a + (b - a) * fraction for a, b in zip(start, goal)
            ))
            if not fast:
                time.sleep(0.035)
        self.joints = goal

    def vertical_move(self, pan, gripper, upwards, fast):
        levels = range(len(self.config["vertical_path_deg"]))
        if not upwards:
            levels = reversed(levels)
        for level in levels:
            self.move(self.joint_target(pan, level, gripper), fast)

    def validate_start(self):
        for color, block in self.blocks.items():
            if block.Parent() != self.stock:
                raise RuntimeError("A block is attached or on the belt; reset or clear it first")
            assert_pose(block.PoseAbs(), self.source_pose(color), color)
        expected = self.arm.expected_poses(self.home)
        for link, frame in self.arm.frames.items():
            assert_pose(frame.PoseAbs(), expected[link], link)
        assert_pose(self.drop.PoseAbs(), self.drop_pose(), "drop zone")

    def verify_arm_clear(self):
        """Prove the complete arm AABBs are outside the conveyor's Y footprint."""
        arm_min_y = math.inf
        for link, element in self.arm.links.items():
            for index, visual in enumerate(element.findall("visual")):
                mesh = visual.find("geometry/mesh").get("filename")
                if mesh not in self.mesh_bounds:
                    self.mesh_bounds[mesh] = mesh_bounds_mm(URDF_PATH.parent / mesh)
                lower, upper = self.mesh_bounds[mesh]
                obj = self.arm_visuals[self.arm.visual_name(link, index)]
                pose = obj.PoseAbs()
                # Select the local AABB corner with the smallest world Y.
                min_y = pose[1, 3] + sum(
                    pose[1, axis] * (lower[axis] if pose[1, axis] >= 0 else upper[axis])
                    for axis in range(3)
                )
                arm_min_y = min(arm_min_y, min_y)
        conveyor_edge = (
            self.conveyor.PoseAbs().Pos()[1] + self.config["conveyor"]["length_mm"] / 2
        )
        clearance = arm_min_y - conveyor_edge
        if clearance < self.config["arm_clearance_mm"]:
            raise AssertionError(f"Arm not clear of conveyor: {clearance:.2f} mm")
        return clearance

    def run(self, color, fast=False):
        if color not in COLORS:
            raise ValueError(f"Unsupported color: {color}")
        self.validate_start()
        block = self.blocks[color]
        remaining = {name: item.PoseAbs() for name, item in self.blocks.items() if name != color}
        initial = block.PoseAbs()
        pan = self.config["source_pan_deg"][color]
        drop_pan = self.config["drop_pan_deg"]
        high = len(self.config["vertical_path_deg"]) - 1

        self.move(self.joint_target(pan, high, self.open_angle), fast)
        self.vertical_move(pan, self.open_angle, False, fast)
        self.move(self.joint_target(pan, 0, self.grasp_angle), fast)
        assert_pose(block.PoseAbs(), self.tcp.PoseAbs() * self.contact, "grasp alignment")
        block.setParentStatic(self.tcp)
        if block.Parent() != self.tcp:
            raise AssertionError("Block attachment failed")
        assert_pose(block.PoseAbs(), initial, "attach without teleport")
        print(f"{color}: GRASPED")

        self.vertical_move(pan, self.grasp_angle, True, fast)
        assert_pose(block.PoseAbs(), self.tcp.PoseAbs() * self.contact, "carried block")
        assert_pose(block.PoseAbs(), self.block_pose(pan, high), "lifted position")
        self.move(self.joint_target(drop_pan, high, self.grasp_angle), fast)
        assert_pose(block.PoseAbs(), self.block_pose(drop_pan, high), "transfer position")
        self.vertical_move(drop_pan, self.grasp_angle, False, fast)
        assert_pose(block.PoseAbs(), self.drop.PoseAbs(), "drop alignment")
        block.setParentStatic(self.conveyor)
        if block.Parent() != self.conveyor:
            raise AssertionError("Block release failed")
        self.move(self.joint_target(drop_pan, 0, self.open_angle), fast)
        assert_pose(block.PoseAbs(), self.drop.PoseAbs(), "released block")
        print(f"{color}: BLOCK_PLACED")

        self.vertical_move(drop_pan, self.open_angle, True, fast)
        self.move(self.home, fast)
        assert_pose(block.PoseAbs(), self.drop.PoseAbs(), "block after retreat")
        for name, pose in remaining.items():
            if self.blocks[name].Parent() != self.stock:
                raise AssertionError(f"Other block moved: {name}")
            assert_pose(self.blocks[name].PoseAbs(), pose, name)
        for link, pose in self.arm.expected_poses(self.home).items():
            assert_pose(self.arm.frames[link].PoseAbs(), pose, link)
        clearance = self.verify_arm_clear()
        print(f"{color}: ARM_CLEAR ({clearance:.2f} mm), non-target blocks unchanged")

    def verify(self):
        """Run each color from an independent, identical initial scene."""
        for color in COLORS:
            self.reset()
            self.run(color, fast=True)
            try:
                self.run(next(other for other in COLORS if other != color), fast=True)
            except RuntimeError:
                assert_pose(self.blocks[color].PoseAbs(), self.drop.PoseAbs(), color)
                print("PASS occupied belt blocked the next pick")
            else:
                raise AssertionError("Occupied belt accepted another pick")
        self.reset()
        print("PASS all three colors; scene reset")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    build = commands.add_parser("build")
    build.add_argument("--output", type=Path, default=STATION_PATH)
    run = commands.add_parser("run")
    run.add_argument("color", choices=COLORS)
    run.add_argument("--fast", action="store_true", help="Skip motion interpolation")
    commands.add_parser("reset")
    commands.add_parser("verify")
    args = parser.parse_args()

    with socket.create_connection(("127.0.0.1", 20500), timeout=2):
        pass
    rdk = Robolink(robodk_ip="127.0.0.1", port=20500)
    try:
        if rdk.RunMode() != RUNMODE_SIMULATE:
            raise RuntimeError("RoboDK must be in simulation mode")
        workcell = PickPlaceWorkcell(rdk)
        if args.command == "build":
            workcell.build(args.output.resolve())
        else:
            workcell.connect()
            if args.command == "run":
                workcell.run(args.color, args.fast)
            elif args.command == "reset":
                workcell.reset()
            else:
                workcell.verify()
    finally:
        rdk.Disconnect()


if __name__ == "__main__":
    main()
