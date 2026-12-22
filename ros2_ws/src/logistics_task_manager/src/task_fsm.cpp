#include "logistics_task_manager/task_fsm.hpp"

#include <algorithm>
#include <array>
#include <ranges>
#include <span>
#include <utility>

#include <nlohmann/json.hpp>

namespace rlp::task_manager {
namespace {

using namespace std::chrono_literals;

constexpr std::array<std::string_view, 5> kTaskStartKeys{"v", "type", "kiosk_id", "order_id",
                                                         "color"};
constexpr std::array<std::string_view, 4> kTaskReceivedKeys{"v", "type", "kiosk_id", "order_id"};
constexpr std::array<std::string_view, 3> kTaskReleaseKeys{"v", "type", "order_id"};
constexpr std::array<std::string_view, 6> kErrorKeys{"v", "type", "request_id", "order_id",
                                                     "error_code", "message"};

// Object keys are unique, so equal size plus "every key is expected" means an exact key set.
// Comparing string_views avoids the temporary std::string a json::contains() lookup would need.
bool has_exact_keys(const nlohmann::json &obj, std::span<const std::string_view> keys) {
    if (!obj.is_object() || obj.size() != keys.size()) {
        return false;
    }
    for (const auto &item : obj.items()) {
        if (std::ranges::find(keys, std::string_view{item.key()}) == keys.end()) {
            return false;
        }
    }
    return true;
}

bool get_string_field(const nlohmann::json &obj, const char *key, std::string &out) {
    const auto it = obj.find(key);
    if (it == obj.end() || !it->is_string()) {
        return false;
    }
    out = it->get<std::string>();
    return true;
}

std::chrono::milliseconds timeout_for_kind(const TaskManagerConfig &cfg, ActionKind kind) {
    using enum ActionKind;
    switch (kind) {
    case PickAndPlace:
        return cfg.picking_timeout;
    case Transfer:
        return cfg.transferring_timeout;
    case Load:
        return cfg.loading_timeout;
    case NavigateDeliver:
        return cfg.delivering_timeout;
    case NavigateReturn:
        return cfg.returning_timeout;
    case None:
        return 0ms;
    }
    return 0ms;
}

std::string_view evaluate_device_result(ActionTerminalStatus status, const std::string &error_code,
                                        bool confirm_a, bool confirm_b,
                                        std::string_view default_fail_code) {
    using enum ActionTerminalStatus;
    if (status == Succeeded) {
        if (error_code == kErrorOk && confirm_a && confirm_b) {
            return kErrorOk;
        }
        return kErrorResultUnknown;
    }
    if (status == Unknown) {
        return kErrorResultUnknown;
    }
    if (status == Canceled) {
        if (is_valid_error_code(error_code) && error_code != kErrorOk) {
            return error_code;
        }
        return kErrorCanceled;
    }
    if (is_valid_error_code(error_code) && error_code != kErrorOk) {
        return error_code;
    }
    return default_fail_code;
}

} // namespace

std::string serialize_task_status(const TaskStatusSnapshot &snapshot) {
    nlohmann::json frame = {
        {"v", kProtocolVersion},
        {"type", "task.status"},
        {"kiosk_id", snapshot.kiosk_id},
        {"order_id", snapshot.order_id},
        {"color", snapshot.color},
        {"seq", snapshot.seq},
        {"state", to_string(snapshot.state)},
        {"error_code", snapshot.error_code},
        {"message", snapshot.message},
    };
    return frame.dump();
}

std::string serialize_error_frame(std::string_view order_id, std::string_view error_code,
                                  std::string_view message, std::string_view request_id) {
    nlohmann::json frame = {
        {"v", kProtocolVersion},
        {"type", "error"},
        {"request_id", request_id},
        {"order_id", order_id},
        {"error_code", error_code},
        {"message", message},
    };
    return frame.dump();
}

ParsedServerMessage parse_server_frame(std::string_view raw_json) {
    ParsedServerMessage out;
    if (raw_json.size() > kMaxWsFrameBytes) {
        out.parse_error = "WebSocket 프레임 크기가 허용 한도를 초과했습니다.";
        return out;
    }

    const nlohmann::json json = nlohmann::json::parse(raw_json, nullptr, false);
    if (json.is_discarded() || !json.is_object()) {
        out.parse_error = "올바른 JSON 객체가 아닙니다.";
        return out;
    }

    const auto v_it = json.find("v");
    if (v_it == json.end() || !v_it->is_number_integer() || v_it->get<int>() != kProtocolVersion) {
        out.parse_error = "지원하지 않는 프로토콜 버전입니다.";
        return out;
    }

    std::string type;
    if (!get_string_field(json, "type", type)) {
        out.parse_error = "메시지 type 필드가 올바르지 않습니다.";
        return out;
    }

    if (type == "task.start") {
        if (!has_exact_keys(json, kTaskStartKeys) ||
            !get_string_field(json, "kiosk_id", out.kiosk_id) ||
            !get_string_field(json, "order_id", out.order_id) ||
            !get_string_field(json, "color", out.color) || !is_valid_id(out.kiosk_id) ||
            !is_valid_id(out.order_id) || !is_valid_color(out.color)) {
            out.parse_error = "task.start 필드가 규격과 다릅니다.";
            return out;
        }
        out.type = ServerMessageType::TaskStart;
        return out;
    }

    if (type == "task.received") {
        if (!has_exact_keys(json, kTaskReceivedKeys) ||
            !get_string_field(json, "kiosk_id", out.kiosk_id) ||
            !get_string_field(json, "order_id", out.order_id) || !is_valid_id(out.kiosk_id) ||
            !is_valid_id(out.order_id)) {
            out.parse_error = "task.received 필드가 규격과 다릅니다.";
            return out;
        }
        out.type = ServerMessageType::TaskReceived;
        return out;
    }

    if (type == "task.release") {
        if (!has_exact_keys(json, kTaskReleaseKeys) ||
            !get_string_field(json, "order_id", out.order_id) || !is_valid_id(out.order_id)) {
            out.parse_error = "task.release 필드가 규격과 다릅니다.";
            return out;
        }
        out.type = ServerMessageType::TaskRelease;
        return out;
    }

    if (type == "error") {
        if (!has_exact_keys(json, kErrorKeys) ||
            !get_string_field(json, "request_id", out.request_id) ||
            !get_string_field(json, "order_id", out.order_id) ||
            !get_string_field(json, "error_code", out.error_code) ||
            !get_string_field(json, "message", out.message)) {
            out.parse_error = "error 메시지 필드가 규격과 다릅니다.";
            return out;
        }
        out.type = ServerMessageType::Error;
        return out;
    }

    out.parse_error = "지원하지 않는 서버 메시지 type입니다: " + type;
    return out;
}

TaskFsm::TaskFsm(TaskManagerConfig config) : config_(std::move(config)) {}

TaskStatusSnapshot TaskFsm::snapshot() const {
    if (!active_order_ || state_ == TaskState::Idle) {
        return TaskStatusSnapshot{
            .order_id = "",
            .kiosk_id = "",
            .color = "",
            .seq = 0,
            .state = TaskState::Idle,
            .error_code = std::string(kErrorOk),
            .message = "",
        };
    }
    return TaskStatusSnapshot{
        .order_id = active_order_->order_id,
        .kiosk_id = active_order_->kiosk_id,
        .color = active_order_->color,
        .seq = seq_,
        .state = state_,
        .error_code = state_ == TaskState::Error ? error_code_ : std::string(kErrorOk),
        .message = state_ == TaskState::Error ? error_message_ : std::string(),
    };
}

std::vector<FsmEffect> TaskFsm::on_ws_connected(std::chrono::steady_clock::time_point now) {
    std::vector<FsmEffect> effects;
    ws_connected_ = true;
    ws_synced_ = (state_ == TaskState::Idle || state_ == TaskState::Error);
    log_info("WebSocket 연결됨, 현재 상태 전송 (" + std::to_string(elapsed_ms(now)) + "ms)",
             effects);
    effects.push_back(SendWsStatusEffect{.snapshot = snapshot()});
    return effects;
}

std::vector<FsmEffect> TaskFsm::on_ws_disconnected(std::chrono::steady_clock::time_point now) {
    std::vector<FsmEffect> effects;
    ws_connected_ = false;
    ws_synced_ = false;
    log_error("WebSocket 연결 끊김, 새 물리 단계 전이 보류 (" + std::to_string(elapsed_ms(now)) +
                  "ms)",
              effects);
    return effects;
}

std::vector<FsmEffect> TaskFsm::on_server_message(const ParsedServerMessage &msg,
                                                  std::chrono::steady_clock::time_point now) {
    using enum ServerMessageType;
    if (msg.type == Invalid) {
        std::vector<FsmEffect> effects;
        effects.push_back(SendWsErrorEffect{.request_id = msg.request_id,
                                            .order_id = msg.order_id,
                                            .error_code = std::string(kErrorInvalidRequest),
                                            .message = msg.parse_error});
        log_error("잘못된 서버 메시지 거절: " + msg.parse_error, effects);
        return effects;
    }

    if (msg.type == Error) {
        std::vector<FsmEffect> effects;
        log_error("서버 오류 알림 수신 code=" + msg.error_code + " msg=" + msg.message, effects);
        return effects;
    }

    if (msg.type == TaskStart) {
        return handle_task_start(msg, now);
    }
    if (msg.type == TaskReceived) {
        return handle_task_received(msg, now);
    }
    return handle_task_release(msg, now);
}

std::vector<FsmEffect> TaskFsm::handle_task_start(const ParsedServerMessage &msg,
                                                  std::chrono::steady_clock::time_point now) {
    std::vector<FsmEffect> effects;

    if (state_ == TaskState::Idle) {
        if (terminated_orders_.contains(msg.order_id)) {
            effects.push_back(SendWsErrorEffect{.request_id = "",
                                                .order_id = msg.order_id,
                                                .error_code = std::string(kErrorInvalidState),
                                                .message = "이미 종료된 주문입니다."});
            return effects;
        }
        if (shutting_down_) {
            effects.push_back(SendWsErrorEffect{.request_id = "",
                                                .order_id = msg.order_id,
                                                .error_code = std::string(kErrorNotReady),
                                                .message = "Task Manager가 종료 중입니다."});
            return effects;
        }
        std::string reason;
        if (!validate_start_preconditions(msg.kiosk_id, reason)) {
            effects.push_back(SendWsErrorEffect{.request_id = "",
                                                .order_id = msg.order_id,
                                                .error_code = std::string(kErrorNotReady),
                                                .message = reason});
            log_error("작업 시작 보류(NOT_READY): order=" + msg.order_id + " reason=" + reason,
                      effects);
            return effects;
        }

        active_order_ = Order{
            .order_id = msg.order_id,
            .kiosk_id = msg.kiosk_id,
            .color = msg.color,
        };
        order_started_at_ = now;
        ws_synced_ = true;
        pending_advance_ = PendingAdvance::None;
        begin_picking(now, effects);
        return effects;
    }

    if (active_order_ && active_order_->order_id == msg.order_id) {
        if (active_order_->kiosk_id != msg.kiosk_id || active_order_->color != msg.color) {
            effects.push_back(
                SendWsErrorEffect{.request_id = "",
                                  .order_id = msg.order_id,
                                  .error_code = std::string(kErrorOrderMismatch),
                                  .message = "진행 중인 주문 정보와 일치하지 않습니다."});
            return effects;
        }
        ws_synced_ = true;
        effects.push_back(SendWsStatusEffect{.snapshot = snapshot()});
        log_info("동일 주문 동기화 확인: order=" + msg.order_id +
                     " state=" + std::string(to_string(state_)),
                 effects);
        resume_pending_advance(now, effects);
        return effects;
    }

    effects.push_back(
        SendWsErrorEffect{.request_id = "",
                          .order_id = msg.order_id,
                          .error_code = std::string(kErrorBusy),
                          .message = "이미 다른 주문을 처리 중이거나 오류 확인 대기 중입니다."});
    log_error("중복/타 주문 시작 거절(BUSY): req_order=" + msg.order_id, effects);
    return effects;
}

std::vector<FsmEffect> TaskFsm::handle_task_received(const ParsedServerMessage &msg,
                                                     std::chrono::steady_clock::time_point now) {
    std::vector<FsmEffect> effects;
    if (!active_order_ || active_order_->order_id != msg.order_id ||
        active_order_->kiosk_id != msg.kiosk_id) {
        effects.push_back(
            SendWsErrorEffect{.request_id = "",
                              .order_id = msg.order_id,
                              .error_code = std::string(kErrorOrderMismatch),
                              .message = "현재 주문과 키오스크 정보가 일치하지 않습니다."});
        return effects;
    }

    if (state_ == TaskState::Returning || state_ == TaskState::Completed) {
        effects.push_back(SendWsStatusEffect{.snapshot = snapshot()});
        log_info("중복 수령 확인 무시 및 현재 상태 회신: order=" + msg.order_id, effects);
        return effects;
    }

    if (state_ != TaskState::WaitReceipt) {
        effects.push_back(
            SendWsErrorEffect{.request_id = "",
                              .order_id = msg.order_id,
                              .error_code = std::string(kErrorInvalidState),
                              .message = "WAIT_RECEIPT 상태에서만 수령을 처리할 수 있습니다."});
        return effects;
    }

    if (shutting_down_ || !ws_connected_ || !ws_synced_ || !servers_ready_) {
        effects.push_back(
            SendWsErrorEffect{.request_id = "",
                              .order_id = msg.order_id,
                              .error_code = std::string(kErrorNotReady),
                              .message = "복귀 시작을 위한 연결 또는 장비 준비가 필요합니다."});
        return effects;
    }

    const auto dest_it = config_.destinations.find(kLoadingStationId);
    if (dest_it == config_.destinations.end() || !dest_it->second.valid ||
        dest_it->second.frame_id != "map") {
        effects.push_back(
            SendWsErrorEffect{.request_id = "",
                              .order_id = msg.order_id,
                              .error_code = std::string(kErrorNotReady),
                              .message = "적재 지점(LOADING_STATION) 좌표가 유효하지 않습니다."});
        return effects;
    }

    begin_returning(dest_it->second, now, effects);
    return effects;
}

std::vector<FsmEffect> TaskFsm::handle_task_release(const ParsedServerMessage &msg,
                                                    std::chrono::steady_clock::time_point now) {
    std::vector<FsmEffect> effects;
    if (state_ == TaskState::Idle) {
        effects.push_back(SendWsStatusEffect{.snapshot = snapshot()});
        return effects;
    }
    if (!active_order_ || active_order_->order_id != msg.order_id) {
        effects.push_back(
            SendWsErrorEffect{.request_id = "",
                              .order_id = msg.order_id,
                              .error_code = std::string(kErrorOrderMismatch),
                              .message = "해제할 주문 ID가 현재 주문과 일치하지 않습니다."});
        return effects;
    }
    if (state_ != TaskState::Completed) {
        effects.push_back(
            SendWsErrorEffect{.request_id = "",
                              .order_id = msg.order_id,
                              .error_code = std::string(kErrorInvalidState),
                              .message = "COMPLETED 상태에서만 작업을 해제할 수 있습니다."});
        return effects;
    }

    reset_to_idle(now, effects);
    return effects;
}

std::vector<FsmEffect> TaskFsm::on_vision_sample(const VisionSample &sample,
                                                 std::chrono::steady_clock::time_point now) {
    std::vector<FsmEffect> effects;

    if (sample.stamp > 0ns) {
        if (last_vision_stamp_ && sample.stamp < *last_vision_stamp_) {
            log_error("역순 Vision 표본 무시", effects);
            if (state_ == TaskState::WaitDock) {
                dock_stable_since_.reset();
            } else if (state_ == TaskState::Loading && pending_advance_ == PendingAdvance::None) {
                evaluate_loading_vision(now, effects);
            }
            return effects;
        }
        last_vision_stamp_ = sample.stamp;
    }

    latest_vision_ = sample;

    if (state_ == TaskState::WaitDock && pending_advance_ == PendingAdvance::None) {
        seen_vision_in_wait_dock_ = true;
        evaluate_wait_dock(now, effects);
    } else if (state_ == TaskState::Loading && pending_advance_ == PendingAdvance::None) {
        evaluate_loading_vision(now, effects);
    }
    return effects;
}

std::vector<FsmEffect> TaskFsm::on_action_accepted(ActionKind kind, std::uint64_t attempt_id,
                                                    const std::string &goal_uuid,
                                                    std::chrono::steady_clock::time_point now) {
    std::vector<FsmEffect> effects;
    if (!active_order_ || state_ == TaskState::Error || state_ == TaskState::Completed ||
        !active_action_ || active_action_->kind != kind ||
        active_action_->attempt_id != attempt_id || active_action_->accepted || goal_uuid.empty()) {
        log_info("만료 또는 불일치 Goal 수락 콜백 무시: kind=" + std::string(to_string(kind)) +
                     " attempt=" + std::to_string(attempt_id),
                 effects);
        return effects;
    }

    active_action_->accepted = true;
    active_action_->goal_uuid = goal_uuid;
    log_info("Action 수락됨: kind=" + std::string(to_string(kind)) + " uuid=" + goal_uuid +
                 " elapsed_ms=" + std::to_string(elapsed_ms(now)),
             effects);
    return effects;
}

std::vector<FsmEffect> TaskFsm::on_action_rejected(ActionKind kind, std::uint64_t attempt_id,
                                                    const std::string &reason,
                                                    std::chrono::steady_clock::time_point now) {
    std::vector<FsmEffect> effects;
    if (!active_order_ || state_ == TaskState::Error || state_ == TaskState::Completed ||
        !active_action_ || active_action_->kind != kind ||
        active_action_->attempt_id != attempt_id || active_action_->accepted) {
        log_info("만료 또는 불일치 Goal 거절 콜백 무시", effects);
        return effects;
    }

    active_action_.reset();
    enter_error(kErrorGoalRejected, reason.empty() ? "장비가 Goal을 거절했습니다." : reason, false,
                now, effects);
    return effects;
}

std::vector<FsmEffect> TaskFsm::on_pick_result(std::uint64_t attempt_id,
                                               const std::string &goal_uuid,
                                               ActionTerminalStatus status,
                                               const std::string &error_code,
                                               const std::string &message, bool block_placed,
                                               bool arm_clear,
                                               std::chrono::steady_clock::time_point now) {
    std::vector<FsmEffect> effects;
    if (!matches_active_result(ActionKind::PickAndPlace, attempt_id, goal_uuid, effects)) {
        return effects;
    }

    active_action_.reset();
    const auto code =
        evaluate_device_result(status, error_code, block_placed, arm_clear, kErrorPickFailed);
    if (code != kErrorOk) {
        const std::string desc =
            !message.empty() ? message
                             : (code == kErrorResultUnknown
                                    ? "SO-ARM 배치 또는 이탈 확인값이 누락되었습니다."
                                    : "SO-ARM 작업이 실패했습니다.");
        enter_error(code, desc, false, now, effects);
        return effects;
    }

    if (ws_connected_ && ws_synced_) {
        begin_transferring(now, effects);
    } else {
        pending_advance_ = PendingAdvance::ToTransferring;
        log_info("WS 미동기화 상태로 TRANSFERRING 전이 보류", effects);
    }
    return effects;
}

std::vector<FsmEffect> TaskFsm::on_transfer_result(
    std::uint64_t attempt_id, const std::string &goal_uuid, ActionTerminalStatus status,
    const std::string &error_code, const std::string &message, bool conveyor_stopped,
    bool block_in_pick_zone, std::chrono::steady_clock::time_point now) {
    std::vector<FsmEffect> effects;
    if (!matches_active_result(ActionKind::Transfer, attempt_id, goal_uuid, effects)) {
        return effects;
    }

    active_action_.reset();
    const auto code = evaluate_device_result(status, error_code, conveyor_stopped,
                                             block_in_pick_zone, kErrorTransferFailed);
    if (code != kErrorOk) {
        const std::string desc =
            !message.empty() ? message
                             : (code == kErrorResultUnknown
                                    ? "컨베이어 정지 또는 픽업 영역 확인값이 누락되었습니다."
                                    : "컨베이어 이송이 실패했습니다.");
        enter_error(code, desc, false, now, effects);
        return effects;
    }

    belt_stopped_at_ = now;
    if (ws_connected_ && ws_synced_) {
        begin_wait_dock(now, effects);
    } else {
        pending_advance_ = PendingAdvance::ToWaitDock;
        log_info("WS 미동기화 상태로 WAIT_DOCK 전이 보류", effects);
    }
    return effects;
}

std::vector<FsmEffect> TaskFsm::on_load_result(std::uint64_t attempt_id,
                                               const std::string &goal_uuid,
                                               ActionTerminalStatus status,
                                               const std::string &error_code,
                                               const std::string &message, bool block_loaded,
                                               bool arm_clear,
                                               std::chrono::steady_clock::time_point now) {
    std::vector<FsmEffect> effects;
    if (!matches_active_result(ActionKind::Load, attempt_id, goal_uuid, effects)) {
        return effects;
    }

    active_action_.reset();
    const auto code =
        evaluate_device_result(status, error_code, block_loaded, arm_clear, kErrorLoadFailed);
    if (code != kErrorOk) {
        const std::string desc =
            !message.empty() ? message
                             : (code == kErrorResultUnknown
                                    ? "Dobot 적재 또는 팔 이탈 확인값이 누락되었습니다."
                                    : "Dobot 적재 작업이 실패했습니다.");
        enter_error(code, desc, false, now, effects);
        return effects;
    }

    // 적재 완료 시점에도 최신 정차 표본이 유효해야 배송으로 넘어간다.
    std::string vision_reason;
    if (!latest_vision_ || !is_vision_fresh_and_ordered(*latest_vision_, now, vision_reason) ||
        !latest_vision_->dock_pose_valid || !latest_vision_->dock_aligned ||
        !latest_vision_->robot_stopped) {
        enter_error(kErrorDockInvalid, "적재 완료 시점 터틀봇 정차 상태가 유효하지 않습니다.",
                    false, now, effects);
        return effects;
    }

    if (ws_connected_ && ws_synced_) {
        begin_delivering(now, effects);
    } else {
        pending_advance_ = PendingAdvance::ToDelivering;
        log_info("WS 미동기화 상태로 DELIVERING 전이 보류", effects);
    }
    return effects;
}

std::vector<FsmEffect> TaskFsm::on_navigate_result(ActionKind kind, std::uint64_t attempt_id,
                                                   const std::string &goal_uuid,
                                                   ActionTerminalStatus status,
                                                   const std::string &message,
                                                   std::chrono::steady_clock::time_point now) {
    std::vector<FsmEffect> effects;
    if (kind != ActionKind::NavigateDeliver && kind != ActionKind::NavigateReturn) {
        return effects;
    }
    if (!matches_active_result(kind, attempt_id, goal_uuid, effects)) {
        return effects;
    }

    active_action_.reset();
    if (status != ActionTerminalStatus::Succeeded) {
        const std::string_view code =
            (status == ActionTerminalStatus::Canceled)
                ? kErrorCanceled
                : (status == ActionTerminalStatus::Unknown ? kErrorResultUnknown : kErrorNavFailed);
        const std::string desc = !message.empty() ? message : "Nav2 주행이 완료되지 않았습니다.";
        enter_error(code, desc, false, now, effects);
        return effects;
    }

    if (kind == ActionKind::NavigateDeliver) {
        if (ws_connected_ && ws_synced_) {
            enter_wait_receipt(now, effects);
        } else {
            pending_advance_ = PendingAdvance::ToWaitReceipt;
            log_info("WS 미동기화 상태로 WAIT_RECEIPT 전이 보류", effects);
        }
    } else {
        if (ws_connected_ && ws_synced_) {
            enter_completed(now, effects);
        } else {
            pending_advance_ = PendingAdvance::ToCompleted;
            log_info("WS 미동기화 상태로 COMPLETED 전이 보류", effects);
        }
    }
    return effects;
}

std::vector<FsmEffect> TaskFsm::on_tick(std::chrono::steady_clock::time_point now) {
    std::vector<FsmEffect> effects;
    if (!active_order_ || state_ == TaskState::Idle || state_ == TaskState::Error ||
        state_ == TaskState::Completed || state_ == TaskState::WaitReceipt ||
        pending_advance_ != PendingAdvance::None) {
        return effects;
    }

    if (state_ == TaskState::WaitDock) {
        evaluate_wait_dock(now, effects);
        if (state_ == TaskState::WaitDock && now >= wait_dock_deadline_) {
            const std::string_view code =
                seen_vision_in_wait_dock_ ? kErrorDockInvalid : kErrorVisionInvalid;
            const std::string reason = seen_vision_in_wait_dock_
                                           ? "제한 시간 내 터틀봇 정차·정렬이 확인되지 않았습니다."
                                           : "벨트 정지 후 유효한 Vision 표본을 수신하지 못했습니다.";
            enter_error(code, reason, false, now, effects);
        }
        return effects;
    }

    if (state_ == TaskState::Loading) {
        evaluate_loading_vision(now, effects);
        if (state_ != TaskState::Loading) {
            return effects;
        }
    }

    if (active_action_) {
        if (!active_action_->accepted && now >= active_action_->accept_deadline) {
            enter_error(kErrorTimeout, "장비 Action 수락 제한 시간을 초과했습니다.", true, now,
                        effects);
            return effects;
        }
        if (now >= active_action_->stage_deadline) {
            enter_error(kErrorTimeout, "작업 단계 제한 시간을 초과했습니다.", true, now, effects);
            return effects;
        }
    }
    return effects;
}

std::vector<FsmEffect> TaskFsm::on_shutdown(std::chrono::steady_clock::time_point now) {
    std::vector<FsmEffect> effects;
    shutting_down_ = true;
    if (active_action_) {
        effects.push_back(CancelActiveGoalEffect{.kind = active_action_->kind,
                                                 .attempt_id = active_action_->attempt_id,
                                                 .goal_uuid = active_action_->goal_uuid,
                                                 .reason = "노드 종료 요청"});
        active_action_.reset();
    }
    log_info("Task Manager 종료 처리 완료 (" + std::to_string(elapsed_ms(now)) + "ms)", effects);
    return effects;
}

bool TaskFsm::matches_active_result(ActionKind expected_kind, std::uint64_t attempt_id,
                                    const std::string &goal_uuid,
                                    std::vector<FsmEffect> &effects) const {
    if (!active_order_ || state_ == TaskState::Error || state_ == TaskState::Completed ||
        pending_advance_ != PendingAdvance::None || !active_action_) {
        log_info("비활성 상태 Action 결과 콜백 무시: kind=" +
                     std::string(to_string(expected_kind)),
                 effects);
        return false;
    }

    TaskState expected_state = TaskState::Idle;
    {
        using enum ActionKind;
        switch (expected_kind) {
        case PickAndPlace:
            expected_state = TaskState::Picking;
            break;
        case Transfer:
            expected_state = TaskState::Transferring;
            break;
        case Load:
            expected_state = TaskState::Loading;
            break;
        case NavigateDeliver:
            expected_state = TaskState::Delivering;
            break;
        case NavigateReturn:
            expected_state = TaskState::Returning;
            break;
        case None:
            return false;
        }
    }

    if (state_ != expected_state || active_action_->kind != expected_kind ||
        active_action_->attempt_id != attempt_id) {
        log_info("단계 또는 시도 ID 불일치 Action 결과 무시: kind=" +
                     std::string(to_string(expected_kind)) + " attempt=" +
                     std::to_string(attempt_id),
                 effects);
        return false;
    }

    if (active_action_->accepted && goal_uuid != active_action_->goal_uuid) {
        log_info("Goal UUID 불일치 Action 결과 무시: recv=" + goal_uuid +
                     " expected=" + active_action_->goal_uuid,
                 effects);
        return false;
    }
    return true;
}

bool TaskFsm::is_vision_fresh_and_ordered(const VisionSample &sample,
                                          std::chrono::steady_clock::time_point now,
                                          std::string &reason) const {
    if (sample.frame_id != config_.vision_frame_id) {
        reason = "Vision 좌표계(" + sample.frame_id + ")가 보정 기준(" +
                 config_.vision_frame_id + ")과 다릅니다.";
        return false;
    }
    if (sample.stamp <= 0ns) {
        reason = "Vision 촬영 시각이 유효하지 않습니다.";
        return false;
    }
    if (sample.ros_now > 0ns) {
        // chrono durations compare across units, so no hand-written ns scaling can overflow.
        const auto ros_age = sample.ros_now - sample.stamp;
        if (ros_age > config_.vision_max_age) {
            reason = "Vision 촬영 시각이 허용 경과 시간을 초과했습니다.";
            return false;
        }
        if (-ros_age > config_.vision_max_future_skew) {
            reason = "Vision 촬영 시각이 미래 시각입니다.";
            return false;
        }
    }
    const auto steady_age = now - sample.received_at;
    if (steady_age < 0ms || steady_age > config_.vision_max_age) {
        reason = "Vision 수신 후 단조 시계 경과 시간이 초과되었습니다.";
        return false;
    }
    return true;
}

bool TaskFsm::is_dock_ready(const VisionSample &sample) const {
    if (!active_order_) {
        return false;
    }
    if (!sample.block_detected || sample.color != active_order_->color ||
        !sample.block_in_pick_zone) {
        return false;
    }
    if (config_.require_block_position_valid && !sample.block_position_valid) {
        return false;
    }
    return sample.dock_pose_valid && sample.dock_aligned && sample.robot_stopped;
}

void TaskFsm::evaluate_wait_dock(std::chrono::steady_clock::time_point now,
                                 std::vector<FsmEffect> &effects) {
    if (!latest_vision_) {
        dock_stable_since_.reset();
        return;
    }
    std::string reason;
    if (!is_vision_fresh_and_ordered(*latest_vision_, now, reason) ||
        latest_vision_->received_at < belt_stopped_at_ || !is_dock_ready(*latest_vision_)) {
        dock_stable_since_.reset();
        return;
    }

    if (!dock_stable_since_) {
        dock_stable_since_ = now;
    }

    if (now - *dock_stable_since_ >= config_.dock_hold) {
        if (ws_connected_ && ws_synced_) {
            begin_loading(now, effects);
        } else {
            pending_advance_ = PendingAdvance::ToLoading;
            log_info("WS 미동기화 상태로 LOADING 전이 보류", effects);
        }
    }
}

void TaskFsm::evaluate_loading_vision(std::chrono::steady_clock::time_point now,
                                      std::vector<FsmEffect> &effects) {
    std::string reason;
    if (!latest_vision_ || !is_vision_fresh_and_ordered(*latest_vision_, now, reason)) {
        enter_error(kErrorDockInvalid,
                    reason.empty() ? "적재 중 Vision 표본이 만료되었습니다." : reason, true, now,
                    effects);
        return;
    }
    if (!latest_vision_->dock_pose_valid || !latest_vision_->dock_aligned ||
        !latest_vision_->robot_stopped) {
        enter_error(kErrorDockInvalid, "적재 중 터틀봇 정차 또는 정렬 확인을 상실했습니다.", true,
                    now, effects);
    }
}

void TaskFsm::resume_pending_advance(std::chrono::steady_clock::time_point now,
                                     std::vector<FsmEffect> &effects) {
    if (!ws_connected_ || !ws_synced_ || shutting_down_ ||
        pending_advance_ == PendingAdvance::None) {
        return;
    }
    const PendingAdvance pending = pending_advance_;
    pending_advance_ = PendingAdvance::None;

    using enum PendingAdvance;
    switch (pending) {
    case ToTransferring:
        begin_transferring(now, effects);
        break;
    case ToWaitDock:
        begin_wait_dock(now, effects);
        break;
    case ToLoading: {
        std::string reason;
        if (latest_vision_ && is_vision_fresh_and_ordered(*latest_vision_, now, reason) &&
            is_dock_ready(*latest_vision_)) {
            begin_loading(now, effects);
        } else {
            dock_stable_since_.reset();
            log_info("재동기화 후 정차 조건 재확인 대기", effects);
        }
        break;
    }
    case ToDelivering:
        begin_delivering(now, effects);
        break;
    case ToWaitReceipt:
        enter_wait_receipt(now, effects);
        break;
    case ToCompleted:
        enter_completed(now, effects);
        break;
    case None:
        break;
    }
}

void TaskFsm::begin_picking(std::chrono::steady_clock::time_point now,
                            std::vector<FsmEffect> &effects) {
    state_ = TaskState::Picking;
    seq_ = 1;
    error_code_ = std::string(kErrorOk);
    error_message_.clear();
    stage_started_at_ = now;
    dock_stable_since_.reset();

    const std::uint64_t attempt_id = next_attempt_id_++;
    active_action_ = ActiveAction{
        .kind = ActionKind::PickAndPlace,
        .attempt_id = attempt_id,
        .accepted = false,
        .goal_uuid = "",
        .accept_deadline = now + config_.action_accept_timeout,
        .stage_deadline = now + timeout_for_kind(config_, ActionKind::PickAndPlace),
    };

    emit_status(effects);
    effects.push_back(
        SendPickAndPlaceGoalEffect{.attempt_id = attempt_id, .order = *active_order_});
    log_info("PICKING 시작: order=" + active_order_->order_id + " color=" + active_order_->color +
                 " attempt=" + std::to_string(attempt_id),
             effects);
}

void TaskFsm::begin_transferring(std::chrono::steady_clock::time_point now,
                                 std::vector<FsmEffect> &effects) {
    if (!servers_ready_ || shutting_down_) {
        enter_error(kErrorNotReady, "컨베이어 Action 서버가 준비되지 않았습니다.", false, now,
                    effects);
        return;
    }
    state_ = TaskState::Transferring;
    seq_ = 2;
    stage_started_at_ = now;

    const std::uint64_t attempt_id = next_attempt_id_++;
    active_action_ = ActiveAction{
        .kind = ActionKind::Transfer,
        .attempt_id = attempt_id,
        .accepted = false,
        .goal_uuid = "",
        .accept_deadline = now + config_.action_accept_timeout,
        .stage_deadline = now + timeout_for_kind(config_, ActionKind::Transfer),
    };

    emit_status(effects);
    effects.push_back(SendTransferGoalEffect{.attempt_id = attempt_id, .order = *active_order_});
    log_info("TRANSFERRING 시작: order=" + active_order_->order_id +
                 " attempt=" + std::to_string(attempt_id),
             effects);
}

void TaskFsm::begin_wait_dock(std::chrono::steady_clock::time_point now,
                              std::vector<FsmEffect> &effects) {
    state_ = TaskState::WaitDock;
    seq_ = 3;
    stage_started_at_ = now;
    wait_dock_deadline_ = now + config_.wait_dock_timeout;
    latest_vision_.reset();
    dock_stable_since_.reset();
    seen_vision_in_wait_dock_ = false;

    emit_status(effects);
    log_info("WAIT_DOCK 진입: order=" + active_order_->order_id, effects);
}

void TaskFsm::begin_loading(std::chrono::steady_clock::time_point now,
                            std::vector<FsmEffect> &effects) {
    if (!servers_ready_ || shutting_down_) {
        enter_error(kErrorNotReady, "Dobot Action 서버가 준비되지 않았습니다.", false, now,
                    effects);
        return;
    }
    state_ = TaskState::Loading;
    seq_ = 4;
    stage_started_at_ = now;

    const std::uint64_t attempt_id = next_attempt_id_++;
    active_action_ = ActiveAction{
        .kind = ActionKind::Load,
        .attempt_id = attempt_id,
        .accepted = false,
        .goal_uuid = "",
        .accept_deadline = now + config_.action_accept_timeout,
        .stage_deadline = now + timeout_for_kind(config_, ActionKind::Load),
    };

    emit_status(effects);
    effects.push_back(SendLoadGoalEffect{.attempt_id = attempt_id, .order = *active_order_});
    log_info("LOADING 시작: order=" + active_order_->order_id +
                 " attempt=" + std::to_string(attempt_id),
             effects);
}

void TaskFsm::begin_delivering(std::chrono::steady_clock::time_point now,
                               std::vector<FsmEffect> &effects) {
    const auto dest_it = config_.destinations.find(active_order_->kiosk_id);
    if (!servers_ready_ || shutting_down_ || dest_it == config_.destinations.end() ||
        !dest_it->second.valid || dest_it->second.frame_id != "map") {
        enter_error(kErrorNotReady, "배송 목적지 또는 Nav2 서버가 준비되지 않았습니다.", false,
                    now, effects);
        return;
    }

    state_ = TaskState::Delivering;
    seq_ = 5;
    stage_started_at_ = now;

    const std::uint64_t attempt_id = next_attempt_id_++;
    active_action_ = ActiveAction{
        .kind = ActionKind::NavigateDeliver,
        .attempt_id = attempt_id,
        .accepted = false,
        .goal_uuid = "",
        .accept_deadline = now + config_.action_accept_timeout,
        .stage_deadline = now + timeout_for_kind(config_, ActionKind::NavigateDeliver),
    };

    emit_status(effects);
    effects.push_back(SendNavigateGoalEffect{.kind = ActionKind::NavigateDeliver,
                                             .attempt_id = attempt_id,
                                             .order = *active_order_,
                                             .destination_id = active_order_->kiosk_id,
                                             .pose = dest_it->second});
    log_info("DELIVERING 시작: order=" + active_order_->order_id +
                 " dest=" + active_order_->kiosk_id,
             effects);
}

void TaskFsm::enter_wait_receipt(std::chrono::steady_clock::time_point now,
                                 std::vector<FsmEffect> &effects) {
    state_ = TaskState::WaitReceipt;
    seq_ = 6;
    stage_started_at_ = now;
    active_action_.reset();

    emit_status(effects);
    log_info("WAIT_RECEIPT 진입(수령 확인 대기): order=" + active_order_->order_id, effects);
}

void TaskFsm::begin_returning(const DestinationPose &loading_station,
                              std::chrono::steady_clock::time_point now,
                              std::vector<FsmEffect> &effects) {
    state_ = TaskState::Returning;
    seq_ = 7;
    stage_started_at_ = now;

    const std::uint64_t attempt_id = next_attempt_id_++;
    active_action_ = ActiveAction{
        .kind = ActionKind::NavigateReturn,
        .attempt_id = attempt_id,
        .accepted = false,
        .goal_uuid = "",
        .accept_deadline = now + config_.action_accept_timeout,
        .stage_deadline = now + timeout_for_kind(config_, ActionKind::NavigateReturn),
    };

    emit_status(effects);
    effects.push_back(SendNavigateGoalEffect{.kind = ActionKind::NavigateReturn,
                                             .attempt_id = attempt_id,
                                             .order = *active_order_,
                                             .destination_id = std::string(kLoadingStationId),
                                             .pose = loading_station});
    log_info("RETURNING 시작: order=" + active_order_->order_id, effects);
}

void TaskFsm::enter_completed(std::chrono::steady_clock::time_point now,
                              std::vector<FsmEffect> &effects) {
    state_ = TaskState::Completed;
    seq_ = 8;
    stage_started_at_ = now;
    active_action_.reset();

    emit_status(effects);
    log_info("COMPLETED 진입(해제 대기): order=" + active_order_->order_id +
                 " elapsed_ms=" + std::to_string(elapsed_ms(now)),
             effects);
}

void TaskFsm::enter_error(std::string_view error_code, const std::string &message,
                          bool cancel_active, std::chrono::steady_clock::time_point now,
                          std::vector<FsmEffect> &effects) {
    if (cancel_active && active_action_) {
        effects.push_back(CancelActiveGoalEffect{.kind = active_action_->kind,
                                                 .attempt_id = active_action_->attempt_id,
                                                 .goal_uuid = active_action_->goal_uuid,
                                                 .reason = message});
    }
    active_action_.reset();
    pending_advance_ = PendingAdvance::None;
    dock_stable_since_.reset();

    state_ = TaskState::Error;
    seq_ += 1;
    error_code_ = is_valid_error_code(error_code) ? std::string(error_code)
                                                  : std::string(kErrorResultUnknown);
    error_message_ = message.empty() ? "장비 또는 제어 오류가 발생했습니다." : message;

    emit_status(effects);
    log_error("ERROR 전이: order=" + (active_order_ ? active_order_->order_id : std::string("-")) +
                  " seq=" + std::to_string(seq_) + " code=" + error_code_ +
                  " msg=" + error_message_ + " elapsed_ms=" + std::to_string(elapsed_ms(now)),
              effects);
}

void TaskFsm::reset_to_idle(std::chrono::steady_clock::time_point now,
                            std::vector<FsmEffect> &effects) {
    const std::string finished_id = active_order_ ? active_order_->order_id : "";
    remember_terminated_order(finished_id);
    const auto total_ms = elapsed_ms(now);
    active_order_.reset();
    active_action_.reset();
    pending_advance_ = PendingAdvance::None;
    dock_stable_since_.reset();
    state_ = TaskState::Idle;
    seq_ = 0;
    error_code_ = std::string(kErrorOk);
    error_message_.clear();

    emit_status(effects);
    log_info("IDLE 복귀: prev_order=" + finished_id + " total_ms=" + std::to_string(total_ms),
             effects);
}

void TaskFsm::emit_status(std::vector<FsmEffect> &effects) const {
    const TaskStatusSnapshot snap = snapshot();
    effects.push_back(SendWsStatusEffect{.snapshot = snap});
    effects.push_back(PublishRosStatusEffect{.snapshot = snap});
}

void TaskFsm::log_info(std::string msg, std::vector<FsmEffect> &effects) const {
    effects.push_back(LogEventEffect{.is_error = false, .message = std::move(msg)});
}

void TaskFsm::log_error(std::string msg, std::vector<FsmEffect> &effects) const {
    effects.push_back(LogEventEffect{.is_error = true, .message = std::move(msg)});
}

// Bounded history: a long-running node must not grow memory with every completed order.
void TaskFsm::remember_terminated_order(const std::string &order_id) {
    if (order_id.empty() || !terminated_orders_.insert(order_id).second) {
        return;
    }
    terminated_order_history_.push_back(order_id);
    while (terminated_order_history_.size() > kMaxTerminatedOrderHistory) {
        terminated_orders_.erase(terminated_order_history_.front());
        terminated_order_history_.pop_front();
    }
}

std::int64_t TaskFsm::elapsed_ms(std::chrono::steady_clock::time_point now) const {
    if (!active_order_) {
        return 0;
    }
    return std::chrono::duration_cast<std::chrono::milliseconds>(now - order_started_at_).count();
}

bool TaskFsm::validate_start_preconditions(const std::string &kiosk_id, std::string &reason) const {
    if (!is_supported_execution_mode(config_.execution_mode)) {
        reason = "실행 모드(REAL/MOCK/SIM)가 설정되지 않았거나 제어 불가 모드입니다.";
        return false;
    }
    if (!servers_ready_) {
        reason = "필수 ROS 2 Action 서버가 준비되지 않았습니다.";
        return false;
    }
    const auto kiosk_it = config_.destinations.find(kiosk_id);
    if (kiosk_it == config_.destinations.end() || !kiosk_it->second.valid ||
        kiosk_it->second.frame_id != "map") {
        reason = "목적지 좌표(" + kiosk_id + ")가 유효하게 설정되지 않았습니다.";
        return false;
    }
    const auto load_it = config_.destinations.find(kLoadingStationId);
    if (load_it == config_.destinations.end() || !load_it->second.valid ||
        load_it->second.frame_id != "map") {
        reason = "적재 지점(LOADING_STATION) 좌표가 유효하게 설정되지 않았습니다.";
        return false;
    }
    return true;
}

} // namespace rlp::task_manager
