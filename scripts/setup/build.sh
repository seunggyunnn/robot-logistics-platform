#!/usr/bin/env bash
set -eo pipefail
cd "$(dirname "$0")/../../ros2_ws"
# Keep Ubuntu's colcon/setuptools together for this build only.
export PYTHONNOUSERSITE=1
source /opt/ros/humble/setup.bash
args=()
if (( $# )); then
    args=(--packages-up-to "$@")
fi
colcon build --symlink-install --parallel-workers 3 "${args[@]}"
