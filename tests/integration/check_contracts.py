"""Offline v1 contract tests. No sockets, driver imports or hardware commands."""
import copy
import json
import re
import unittest
from pathlib import Path

from rclpy.serialization import deserialize_message, serialize_message
from logistics_interfaces import action
from logistics_interfaces.msg import TaskStatus, VisionStatus

DOCS = Path(__file__).resolve().parents[2] / "docs/interfaces"
SPEC = json.loads((DOCS / "contract-v1.json").read_text(encoding="utf-8"))
EXAMPLE = json.loads((DOCS / "delivery-v1.json").read_text(encoding="utf-8"))


def roundtrip(value):
    return deserialize_message(serialize_message(value), type(value))


def check_delivery(entries):
    """Check the single-order example, not the production dispatcher."""
    def require(valid, reason):
        if not valid:
            raise ValueError(reason)

    path = SPEC["normal_path"]
    start = entries[3]["frame"]
    job = {key: start[key] for key in ("order_id", "color", "kiosk_id")}
    require(job["color"] in SPEC["colors"], "color")
    for key in ("order_id", "kiosk_id"):
        require(re.fullmatch(r"[A-Za-z0-9_-]{1,64}", job[key]), key)
    req = entries[1]["frame"]["request_id"]
    require(re.fullmatch(r"[A-Za-z0-9_-]{1,64}", req), "request_id")
    messages = iter(entries)

    def expect(route, kind, **fields):
        entry = next(messages, None)
        require(entry is not None and entry["route"] == route, route)
        data = entry["frame"]
        require(type(data["v"]) is int, "version")
        require(data == dict(v=SPEC["version"], type=kind, **fields), kind)
        return data

    def idle():
        expect("TM>S", "task.status", order_id="", kiosk_id="", color="",
               state="IDLE", seq=0, error_code="OK", message="")

    idle()
    expect("K>S", "order.create", request_id=req, kiosk_id=job["kiosk_id"], color=job["color"])
    expect("S>K", "order.accepted", request_id=req, **job)
    expect("S>TM", "task.start", **job)
    for seq, state in enumerate(path[1:-1], 1):
        payload = dict(**job, seq=seq, state=state, error_code="OK", message="")
        require(roundtrip(TaskStatus(**payload)) == TaskStatus(**payload), "status")
        for route, kind in (("TM>S", "task.status"), ("S>K", "order.status")):
            frame = expect(route, kind, **payload)
            require(type(frame["seq"]) is int, "seq")
        if state == "WAIT_RECEIPT":
            receipt = next(messages)
            received = receipt["frame"]
            rid = received["request_id"]
            require(rid != req and re.fullmatch(r"[A-Za-z0-9_-]{1,64}", rid), "request_id")
            ids = dict(order_id=job["order_id"], kiosk_id=job["kiosk_id"])
            require(receipt["route"] == "K>S" and received == dict(
                v=1, type="order.received", request_id=rid, **ids), "receipt")
            expect("S>TM", "task.received", **ids)
    expect("S>TM", "task.release", order_id=job["order_id"])
    idle()
    require(next(messages, None) is None, "extra frame")


class ContractTests(unittest.TestCase):
    def test_constants(self):
        for key in SPEC["normal_path"] + SPEC["error_codes"] + ["ERROR", "OK"]:
            self.assertEqual(getattr(TaskStatus, key), key)
        self.assertEqual(len(SPEC["error_codes"]), len(set(SPEC["error_codes"])))

    def test_device_actions(self):
        for stage in ("PICKING", "TRANSFERRING", "LOADING"):
            spec = SPEC["actions"][stage]
            cls = getattr(action, spec["type"].split("/")[-1])
            self.assertEqual(set(cls.Goal.get_fields_and_field_types()), {"order_id", "color"})
            self.assertEqual(set(cls.Result.get_fields_and_field_types()),
                             {"error_code", "message", *spec["confirm"]})
            for color in SPEC["colors"]:
                goal = cls.Goal(order_id="O-001", color=color)
                self.assertEqual(roundtrip(goal), goal)
            feedback = cls.Feedback(phase="MOVING")
            self.assertEqual(roundtrip(feedback), feedback)
            result = cls.Result(error_code=TaskStatus.OK, message="완료")
            self.assertTrue(all(not getattr(result, flag) for flag in spec["confirm"]))
            for flag in spec["confirm"]:
                setattr(result, flag, True)
            self.assertEqual(roundtrip(result), result)

    def test_vision_defaults(self):
        vision = roundtrip(VisionStatus())
        for key in ("dock_pose_valid", "dock_aligned", "robot_stopped",
                    "block_position_valid", "block_in_pick_zone", "block_detected"):
            self.assertFalse(getattr(vision, key))

    def test_complete_trace(self):
        check_delivery(EXAMPLE)

    def test_invalid_traces(self):
        for kind, field, bad in (
            ("order.create", "color", "PURPLE"),
            ("task.received", "order_id", "O-002"),
            ("order.received", "kiosk_id", "KIOSK_B"),
            ("task.release", "order_id", "O-002"),
            ("order.status", "seq", 99),
            ("order.status", "state", "DELIVERING"),
        ):
            with self.subTest(kind=kind, field=field):
                rows = copy.deepcopy(EXAMPLE)
                row = next(e["frame"] for e in rows if e["frame"]["type"] == kind)
                row[field] = bad
                with self.assertRaises(ValueError):
                    check_delivery(rows)
        for kind in ("task.start", "task.received", "task.release"):
            i = next(i for i, e in enumerate(EXAMPLE) if e["frame"]["type"] == kind)
            with self.assertRaises(ValueError):
                check_delivery(EXAMPLE[:i + 1] + EXAMPLE[i:])


if __name__ == "__main__":
    unittest.main(verbosity=2)
