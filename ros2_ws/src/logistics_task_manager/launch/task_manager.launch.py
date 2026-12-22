import os

from ament_index_python.packages import get_package_share_directory
from launch import LaunchDescription
from launch.actions import DeclareLaunchArgument
from launch.substitutions import LaunchConfiguration
from launch_ros.actions import Node


def generate_launch_description():
    pkg_share = get_package_share_directory('logistics_task_manager')
    default_params = os.path.join(pkg_share, 'config', 'task_manager.yaml')

    return LaunchDescription([
        DeclareLaunchArgument(
            'params_file',
            default_value=default_params,
            description='Path to task_manager ROS parameter YAML file.',
        ),
        DeclareLaunchArgument(
            'execution_mode',
            default_value='',
            description='Execution mode (REAL, MOCK, SIM). Empty rejects task.start with NOT_READY.',
        ),
        DeclareLaunchArgument(
            'ws_url',
            default_value='ws://127.0.0.1:8080/ws/task',
            description='WebSocket v1 server /ws/task endpoint URL.',
        ),
        Node(
            package='logistics_task_manager',
            executable='task_manager',
            name='task_manager',
            output='screen',
            parameters=[
                LaunchConfiguration('params_file'),
                {
                    'execution_mode': LaunchConfiguration('execution_mode'),
                    'ws_url': LaunchConfiguration('ws_url'),
                },
            ],
        ),
    ])
