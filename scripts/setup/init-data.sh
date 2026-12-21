#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
mkdir -p data/{rosbags,datasets,checkpoints,logs,database,videos}
