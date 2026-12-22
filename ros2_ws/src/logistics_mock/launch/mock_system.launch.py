import os

from ament_index_python.packages import get_package_share_directory
from launch import LaunchDescription
from launch.actions import DeclareLaunchArgument
from launch.conditions import IfCondition
from launch.substitutions import LaunchConfiguration
from launch_ros.actions import Node


def generate_launch_description():
    pkg_share = get_package_share_directory("logistics_mock")
    default_mock_params = os.path.join(pkg_share, "config", "mock_equipment.yaml")
    default_tm_params = os.path.join(pkg_share, "config", "mock_task_manager.yaml")

    return LaunchDescription([
        DeclareLaunchArgument(
            "scenario",
            default_value="normal",
            description="Mock scenario: normal, pick_arm_not_clear, dock_loss_during_load, pick_reject, vision_wrong_color, pick_timeout.",
        ),
        DeclareLaunchArgument(
            "ws_url",
            default_value="ws://127.0.0.1:8080/ws/task",
            description="WebSocket v1 server /ws/task URL.",
        ),
        DeclareLaunchArgument(
            "with_task_manager",
            default_value="true",
            description="Launch C++ task_manager together with mock_equipment.",
        ),
        DeclareLaunchArgument(
            "mock_params_file",
            default_value=default_mock_params,
            description="YAML parameters for mock_equipment.",
        ),
        DeclareLaunchArgument(
            "task_manager_params",
            default_value=default_tm_params,
            description="YAML parameters for task_manager in MOCK mode.",
        ),
        Node(
            package="logistics_mock",
            executable="mock_equipment",
            name="logistics_mock",
            output="screen",
            parameters=[
                LaunchConfiguration("mock_params_file"),
                {"scenario": LaunchConfiguration("scenario")},
            ],
        ),
        Node(
            package="logistics_task_manager",
            executable="task_manager",
            name="task_manager",
            output="screen",
            condition=IfCondition(LaunchConfiguration("with_task_manager")),
            parameters=[
                LaunchConfiguration("task_manager_params"),
                {
                    "execution_mode": "MOCK",
                    "ws_url": LaunchConfiguration("ws_url"),
                },
            ],
        ),
    ])
