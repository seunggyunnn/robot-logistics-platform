#!/usr/bin/env bash
set -eo pipefail
cd "$(dirname "$0")/../.."
export PYTHONNOUSERSITE=1
source /opt/ros/humble/setup.bash
source ros2_ws/install/local_setup.bash
python3 tests/integration/check_contracts.py
