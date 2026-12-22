import pytest

from logistics_mock.simulator import MockConfig, MockSimulator


def test_normal_flow_updates_vision_and_docking():
    sim = MockSimulator(MockConfig(scenario="normal"))

    snap0 = sim.vision_snapshot()
    assert snap0["frame_id"] == "workcell"
    assert snap0["block_detected"] is False
    assert snap0["dock_pose_valid"] is True
    assert snap0["dock_aligned"] is True
    assert snap0["robot_stopped"] is True

    ok, _ = sim.validate_device_goal("so_arm", "O-001", "RED")
    assert ok
    assert sim.complete_pick("O-001", "RED", False) == ("OK", "", True, True)
    sim.release_action("so_arm")

    ok, _ = sim.validate_device_goal("conveyor", "O-001", "RED")
    assert ok
    assert sim.complete_transfer("O-001", "RED", False) == ("OK", "", True, True)
    sim.release_action("conveyor")

    snap1 = sim.vision_snapshot()
    assert snap1["block_detected"] is True
    assert snap1["color"] == "RED"
    assert snap1["block_in_pick_zone"] is True

    ok, _ = sim.validate_device_goal("dobot", "O-001", "RED")
    assert ok
    assert sim.complete_load("O-001", "RED", False) == ("OK", "", True, True)
    sim.release_action("dobot")

    snap2 = sim.vision_snapshot()
    assert snap2["block_detected"] is False
    assert snap2["block_in_pick_zone"] is False

    # Deliver to KIOSK_A (away from loading station) -> robot stopped, not at dock
    ok, _ = sim.validate_nav_goal("map")
    assert ok
    sim.start_navigate()
    assert sim.vision_snapshot()["robot_stopped"] is False
    assert sim.complete_navigate(2.0, 1.0, False) is True
    sim.release_action("nav2")
    snap3 = sim.vision_snapshot()
    assert snap3["dock_pose_valid"] is False
    assert snap3["robot_stopped"] is True

    # Return to LOADING_STATION -> dock valid and aligned again
    ok, _ = sim.validate_nav_goal("map")
    assert ok
    sim.start_navigate()
    assert sim.complete_navigate(0.0, 0.0, False) is True
    sim.release_action("nav2")
    snap4 = sim.vision_snapshot()
    assert snap4["dock_pose_valid"] is True
    assert snap4["dock_aligned"] is True
    assert snap4["robot_stopped"] is True


def test_rejects_invalid_and_concurrent_goals():
    sim = MockSimulator()
    assert sim.validate_device_goal("so_arm", "bad id", "RED")[0] is False
    assert sim.validate_device_goal("so_arm", "O-001", "YELLOW")[0] is False
    assert sim.validate_nav_goal("odom")[0] is False

    assert sim.validate_device_goal("so_arm", "O-001", "GREEN")[0] is True
    assert sim.validate_device_goal("so_arm", "O-002", "GREEN")[0] is False
    sim.release_action("so_arm")
    assert sim.validate_device_goal("so_arm", "O-002", "GREEN")[0] is True


def test_fault_scenarios():
    # pick_arm_not_clear -> SUCCEEDED with arm_clear=False
    sim_arm = MockSimulator(MockConfig(scenario="pick_arm_not_clear"))
    assert sim_arm.complete_pick("O-001", "RED", False) == (
        "OK",
        "모의 팔 이탈 미확인",
        True,
        False,
    )

    # dock_loss_during_load -> loses alignment/stop flags
    sim_dock = MockSimulator(MockConfig(scenario="dock_loss_during_load"))
    sim_dock.trigger_dock_loss()
    snap = sim_dock.vision_snapshot()
    assert snap["dock_pose_valid"] is False
    assert snap["dock_aligned"] is False
    assert snap["robot_stopped"] is False

    # pick_reject -> rejects SO-ARM goals
    sim_rej = MockSimulator(MockConfig(scenario="pick_reject"))
    assert sim_rej.validate_device_goal("so_arm", "O-001", "RED")[0] is False

    # vision_wrong_color -> publishes mismatched color
    sim_vis = MockSimulator(MockConfig(scenario="vision_wrong_color"))
    sim_vis.complete_transfer("O-001", "RED", False)
    assert sim_vis.vision_snapshot()["color"] == "BLUE"

    # invalid scenario raises
    with pytest.raises(ValueError):
        MockSimulator(MockConfig(scenario="unknown"))
