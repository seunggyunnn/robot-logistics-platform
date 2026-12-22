#pragma once

#include <chrono>
#include <cstdint>
#include <map>
#include <string>

#include "logistics_task_manager/task_state.hpp"

namespace rlp::task_manager {

struct Order {
    std::string order_id;
    std::string kiosk_id;
    std::string color;
};

struct DestinationPose {
    std::string frame_id = "map";
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
    double qx = 0.0;
    double qy = 0.0;
    double qz = 0.0;
    double qw = 1.0;
    bool valid = false;
};

struct VisionSample {
    std::chrono::steady_clock::time_point received_at{};
    std::int64_t stamp_ns = 0;
    std::int64_t ros_now_ns = 0;
    std::string frame_id;
    bool block_detected = false;
    std::string color;
    bool block_in_pick_zone = false;
    bool block_position_valid = false;
    bool dock_pose_valid = false;
    bool dock_aligned = false;
    bool robot_stopped = false;
};

struct TaskStatusSnapshot {
    std::string order_id;
    std::string kiosk_id;
    std::string color;
    std::uint32_t seq = 0;
    TaskState state = TaskState::Idle;
    std::string error_code = std::string(kErrorOk);
    std::string message;
};

struct TaskManagerConfig {
    std::string execution_mode;
    std::string ws_url = "ws://127.0.0.1:8080/ws/task";
    std::int64_t reconnect_interval_ms = 2000;
    std::int64_t tick_interval_ms = 50;
    std::int64_t action_accept_timeout_ms = 3000;
    std::int64_t picking_timeout_ms = 30000;
    std::int64_t transferring_timeout_ms = 15000;
    std::int64_t wait_dock_timeout_ms = 20000;
    std::int64_t loading_timeout_ms = 30000;
    std::int64_t delivering_timeout_ms = 120000;
    std::int64_t returning_timeout_ms = 120000;
    std::string vision_frame_id = "workcell";
    std::int64_t vision_max_age_ms = 500;
    std::int64_t vision_max_future_skew_ms = 100;
    std::int64_t dock_hold_ms = 1000;
    bool require_block_position_valid = false;
    std::map<std::string, DestinationPose> destinations;
};

enum class ServerMessageType : std::uint8_t {
    TaskStart = 0,
    TaskReceived = 1,
    TaskRelease = 2,
    Error = 3,
    Invalid = 4,
};

struct ParsedServerMessage {
    ServerMessageType type = ServerMessageType::Invalid;
    std::string order_id;
    std::string kiosk_id;
    std::string color;
    std::string request_id;
    std::string error_code;
    std::string message;
    std::string parse_error;
};

std::string serialize_task_status(const TaskStatusSnapshot &snapshot);
std::string serialize_error_frame(const std::string &order_id, const std::string &error_code,
                                  const std::string &message, const std::string &request_id = "");
ParsedServerMessage parse_server_frame(const std::string &raw_json);

} // namespace rlp::task_manager
