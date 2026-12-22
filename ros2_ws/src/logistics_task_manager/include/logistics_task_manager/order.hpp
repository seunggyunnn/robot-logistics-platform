#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <string_view>

#include "logistics_task_manager/task_state.hpp"

namespace rlp::task_manager {

struct Order {
    std::string order_id;
    std::string kiosk_id;
    std::string color;

    [[nodiscard]] bool operator==(const Order &) const = default;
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

    [[nodiscard]] bool operator==(const DestinationPose &) const = default;
};

struct VisionSample {
    std::chrono::steady_clock::time_point received_at{};
    std::chrono::nanoseconds stamp{0};
    std::chrono::nanoseconds ros_now{0};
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

    [[nodiscard]] bool operator==(const TaskStatusSnapshot &) const = default;
};

struct TaskManagerConfig {
    using Ms = std::chrono::milliseconds;

    std::string execution_mode;
    std::string ws_url = "ws://127.0.0.1:8080/ws/task";
    Ms reconnect_interval{2000};
    Ms tick_interval{50};
    Ms action_accept_timeout{3000};
    Ms picking_timeout{30000};
    Ms transferring_timeout{15000};
    Ms wait_dock_timeout{20000};
    Ms loading_timeout{30000};
    Ms delivering_timeout{120000};
    Ms returning_timeout{120000};
    std::string vision_frame_id = "workcell";
    Ms vision_max_age{500};
    Ms vision_max_future_skew{100};
    Ms dock_hold{1000};
    bool require_block_position_valid = false;
    std::map<std::string, DestinationPose, std::less<>> destinations;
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

[[nodiscard]] std::string serialize_task_status(const TaskStatusSnapshot &snapshot);
[[nodiscard]] std::string serialize_error_frame(std::string_view order_id,
                                                std::string_view error_code,
                                                std::string_view message,
                                                std::string_view request_id = "");
[[nodiscard]] ParsedServerMessage parse_server_frame(std::string_view raw_json);

} // namespace rlp::task_manager
