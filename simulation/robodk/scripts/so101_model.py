"""Build and exercise the SO-101 follower's URDF link hierarchy in RoboDK."""

import argparse
import math
import socket
import struct
import tempfile
import time
from pathlib import Path
from xml.etree import ElementTree

from robodk import robomath
from robodk.robolink import ITEM_TYPE_FRAME, ITEM_TYPE_OBJECT, RUNMODE_SIMULATE, Robolink


ROOT = Path(__file__).resolve().parents[1]
URDF_PATH = ROOT / "models" / "so_arm" / "so101_new_calib.urdf"
STATION_PATH = ROOT / "stations" / "so101_follower.rdk"
STATION_NAME = "SO101 Follower"
PREFIX = "SO101/"
JOINT_NAMES = (
    "shoulder_pan",
    "shoulder_lift",
    "elbow_flex",
    "wrist_flex",
    "wrist_roll",
    "gripper",
)
ZERO = (0.0,) * len(JOINT_NAMES)


def origin_pose(element):
    """Convert a URDF origin (metres, extrinsic RPY radians) to RoboDK mm."""
    if element is None:
        return robomath.eye(4)
    xyz = [1000.0 * float(v) for v in element.get("xyz", "0 0 0").split()]
    roll, pitch, yaw = map(float, element.get("rpy", "0 0 0").split())
    return (
        robomath.transl(xyz)
        * robomath.rotz(yaw)
        * robomath.roty(pitch)
        * robomath.rotx(roll)
    )


def convert_stl(source, destination, scale):
    """Convert the upstream binary STL vertices from metres to millimetres."""
    data = bytearray(source.read_bytes())
    count = struct.unpack_from("<I", data, 80)[0]
    if len(data) != 84 + 50 * count:
        raise ValueError(f"Expected a binary STL: {source}")
    for offset in range(84, len(data), 50):
        # The first three floats are the unit normal; only scale the vertices.
        vertices = struct.unpack_from("<9f", data, offset + 12)
        struct.pack_into("<9f", data, offset + 12, *(v * scale for v in vertices))
    destination.write_bytes(data)


class SO101Model:
    def __init__(self, rdk):
        self.rdk = rdk
        self.urdf = ElementTree.parse(URDF_PATH).getroot()
        self.links = {link.get("name"): link for link in self.urdf.findall("link")}
        self.joints = {joint.get("name"): joint for joint in self.urdf.findall("joint")}
        self.children = {
            joint.find("child").get("link"): joint for joint in self.joints.values()
        }
        (self.root_link,) = self.links.keys() - self.children.keys()
        self.frames = {}

    @staticmethod
    def frame_name(link):
        return PREFIX + link

    @staticmethod
    def visual_name(link, index):
        return f"{PREFIX}{link}/visual_{index}"

    @staticmethod
    def joint_pose(joint, angle=0.0):
        pose = origin_pose(joint.find("origin"))
        if joint.get("type") == "fixed":
            return pose
        if joint.get("type") != "revolute":
            raise ValueError(f"Unsupported joint: {joint.get('name')}")
        axis = tuple(map(float, joint.find("axis").get("xyz").split()))
        if axis != (0.0, 0.0, 1.0):
            raise ValueError(f"Unexpected joint axis: {joint.get('name')}")
        return pose * robomath.rotz(angle)

    def build(self, output):
        if output.exists():
            raise FileExistsError(f"Station already exists: {output}")
        if any(station.Name() == STATION_NAME for station in self.rdk.getOpenStations()):
            raise RuntimeError(f"Close the existing {STATION_NAME} station before rebuilding")

        station = self.rdk.AddStation(STATION_NAME)
        self.rdk.setActiveStation(station)
        self.rdk.Render(False)
        try:
            with tempfile.TemporaryDirectory(prefix="so101-mesh-") as directory:
                self.add_link(self.root_link, station, Path(directory))
        finally:
            self.rdk.Render(True)
        self.rdk.Command("FitAll")
        self.rdk.Save(str(output), station)
        if not output.is_file() or output.stat().st_size == 0:
            raise RuntimeError(f"RoboDK did not save {output}")
        print(f"Saved {output}")

    def add_link(self, link, parent, mesh_dir):
        frame = self.rdk.AddFrame(self.frame_name(link), parent)
        if not frame.Valid():
            raise RuntimeError(f"Cannot create frame: {link}")
        if link in self.children:
            frame.setPose(self.joint_pose(self.children[link]))
        # The frame is the joint transform; hide its axis marker in the 3D view.
        frame.setVisible(False)
        self.frames[link] = frame

        for index, visual in enumerate(self.links[link].findall("visual")):
            mesh_name = visual.find("geometry/mesh").get("filename")
            source = URDF_PATH.parent / mesh_name
            converted = mesh_dir / source.name
            if not converted.exists():
                convert_stl(source, converted, 1000.0)
            obj = self.rdk.AddFile(str(converted), frame)
            if not obj.Valid():
                raise RuntimeError(f"Cannot load {mesh_name}")
            obj.setName(self.visual_name(link, index))
            obj.setPose(origin_pose(visual.find("origin")))
            material = visual.find("material").get("name")
            color = self.urdf.find(f"material[@name='{material}']/color")
            obj.setColor([float(value) for value in color.get("rgba").split()])
            obj.setVisible(True, 0)

        for child, joint in self.children.items():
            if joint.find("parent").get("link") == link:
                self.add_link(child, frame, mesh_dir)

    def connect_frames(self):
        """Resolve the model in the active station, checking exact frame names."""
        frames = {
            item.Name(): item for item in self.rdk.ItemList(ITEM_TYPE_FRAME)
        }
        missing = self.links.keys() - {
            name.removeprefix(PREFIX) for name in frames if name.startswith(PREFIX)
        }
        if missing:
            raise RuntimeError(f"Open the SO101 follower station; missing frames: {missing}")
        self.frames = {link: frames[self.frame_name(link)] for link in self.links}

    def set_joints(self, degrees):
        """Set six absolute URDF joint angles in degrees, after validating every angle."""
        if len(degrees) != len(JOINT_NAMES):
            raise ValueError("Expected six angles in shoulder-to-gripper order")
        frames, poses = [], []
        for name, degree in zip(JOINT_NAMES, degrees):
            joint = self.joints[name]
            radian = math.radians(degree)
            lower = float(joint.find("limit").get("lower"))
            upper = float(joint.find("limit").get("upper"))
            if not math.isfinite(radian) or not lower <= radian <= upper:
                raise ValueError(
                    f"{name}: {degree} deg outside "
                    f"[{math.degrees(lower):.2f}, {math.degrees(upper):.2f}] deg"
                )
            frames.append(self.frames[joint.find("child").get("link")])
            poses.append(self.joint_pose(joint, radian))
        self.rdk.setPoses(frames, poses)

    def expected_poses(self, degrees):
        angles = dict(zip(JOINT_NAMES, map(math.radians, degrees)))
        poses = {self.root_link: self.frames[self.root_link].PoseAbs()}
        pending = dict(self.children)
        while pending:
            for child, joint in list(pending.items()):
                parent = joint.find("parent").get("link")
                if parent in poses:
                    poses[child] = poses[parent] * self.joint_pose(
                        joint, angles.get(joint.get("name"), 0.0)
                    )
                    del pending[child]
        return poses

    def verify(self):
        """Check each joint and visual pose against the URDF, restoring the pose."""
        saved = {link: frame.Pose() for link, frame in self.frames.items()}
        objects = {
            obj.Name(): obj for obj in self.rdk.ItemList(ITEM_TYPE_OBJECT)
            if obj.Name().startswith(PREFIX)
        }
        try:
            for index, joint in enumerate(JOINT_NAMES):
                sample = list(ZERO)
                sample[index] = 20.0
                self.set_joints(sample)
                expected = self.expected_poses(sample)
                for link, pose in expected.items():
                    assert_pose(self.frames[link].PoseAbs(), pose, link)
                    for visual_index, visual in enumerate(self.links[link].findall("visual")):
                        name = self.visual_name(link, visual_index)
                        obj = objects[name]
                        assert_pose(
                            obj.PoseAbs(), pose * origin_pose(visual.find("origin")), name
                        )
                print(f"PASS {joint}: 20 deg, link and visual poses match")
            before = {link: frame.Pose() for link, frame in self.frames.items()}
            invalid = list(ZERO)
            invalid[-1] = 180.0
            try:
                self.set_joints(invalid)
            except ValueError:
                print("PASS out-of-range gripper target rejected")
            else:
                raise AssertionError("Out-of-range gripper target accepted")
            for link, frame in self.frames.items():
                assert_pose(frame.Pose(), before[link], link)
            print("PASS invalid target left all joint poses unchanged")
            print(f"Verified {len(self.frames)} frames and {len(objects)} visual objects")
        finally:
            self.rdk.setPoses(list(self.frames.values()), [saved[link] for link in self.frames])

    def demo(self):
        """Show a smooth joint-space demonstration entirely inside RoboDK."""
        self.set_joints(ZERO)
        target = (30.0, -25.0, 30.0, 15.0, -20.0, 50.0)
        for fraction in [i / 40 for i in range(1, 41)] + [i / 40 for i in range(39, -1, -1)]:
            self.set_joints([value * fraction for value in target])
            time.sleep(0.04)


def assert_pose(actual, expected, name):
    error = max(abs(actual[row, col] - expected[row, col]) for row in range(4) for col in range(4))
    if error > 1e-3:
        raise AssertionError(f"{name}: pose mismatch ({error:.6g})")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    build = commands.add_parser("build", help="Build a new SO101 station from the URDF")
    build.add_argument("--output", type=Path, default=STATION_PATH)
    move = commands.add_parser("joints", help="Set six URDF joint angles in degrees")
    move.add_argument("angles", type=float, nargs=6, metavar="DEG")
    commands.add_parser("verify", help="Verify joint and visual geometry in the active station")
    commands.add_parser("demo", help="Preview joint movement in the active station")
    args = parser.parse_args()

    # Only connect to a running desktop simulator on localhost.
    with socket.create_connection(("127.0.0.1", 20500), timeout=2):
        pass
    rdk = Robolink(robodk_ip="127.0.0.1", port=20500)
    try:
        if rdk.RunMode() != RUNMODE_SIMULATE:
            raise RuntimeError("RoboDK must be in simulation mode")
        model = SO101Model(rdk)
        if args.command == "build":
            model.build(args.output.resolve())
        else:
            model.connect_frames()
            if args.command == "joints":
                model.set_joints(args.angles)
            elif args.command == "verify":
                model.verify()
            else:
                model.demo()
    finally:
        rdk.Disconnect()


if __name__ == "__main__":
    main()
