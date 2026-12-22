#pragma once

#include <chrono>
#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <variant>
#include <vector>

#include "logistics_task_manager/order.hpp"
#include "logistics_task_manager/task_state.hpp"

namespace rlp::task_manager {

struct SendWsStatusEffect {
    TaskStatusSnapshot snapshot;
};

struct SendWsErrorEffect {
    std::string request_id;
    std::string order_id;
    std::string error_code;
    std::string message;
};

struct PublishRosStatusEffect {
    TaskStatusSnapshot snapshot;
};

struct SendPickAndPlaceGoalEffect {
    std::uint64_t attempt_id = 0;
    Order order;
};

struct SendTransferGoalEffect {
    std::uint64_t attempt_id = 0;
    Order order;
};

struct SendLoadGoalEffect {
    std::uint64_t attempt_id = 0;
    Order order;
};

struct SendNavigateGoalEffect {
    ActionKind kind = ActionKind::None;
    std::uint64_t attempt_id = 0;
    Order order;
    std::string destination_id;
    DestinationPose pose;
};

struct CancelActiveGoalEffect {
    ActionKind kind = ActionKind::None;
    std::uint64_t attempt_id = 0;
    std::string goal_uuid;
    std::string reason;
};

struct LogEventEffect {
    bool is_error = false;
    std::string message;
};

using FsmEffect =
    std::variant<SendWsStatusEffect, SendWsErrorEffect, PublishRosStatusEffect,
                 SendPickAndPlaceGoalEffect, SendTransferGoalEffect, SendLoadGoalEffect,
                 SendNavigateGoalEffect, CancelActiveGoalEffect, LogEventEffect>;

/**
 * Deterministic single-order FSM for C++20 Task Manager (TM-001 ~ TM-008).
 * Performs no blocking I/O; callers execute emitted FsmEffect commands.
 */
class TaskFsm {
  public:
    explicit TaskFsm(TaskManagerConfig config);

    void set_servers_ready(bool ready) noexcept { servers_ready_ = ready; }
    bool servers_ready() const noexcept { return servers_ready_; }
    bool ws_connected() const noexcept { return ws_connected_; }
    bool ws_synced() const noexcept { return ws_synced_; }
    bool shutting_down() const noexcept { return shutting_down_; }
    TaskState state() const noexcept { return state_; }
    std::uint32_t seq() const noexcept { return seq_; }
    const std::optional<Order> &active_order() const noexcept { return active_order_; }
    TaskStatusSnapshot snapshot() const;

    std::vector<FsmEffect> on_ws_connected(std::chrono::steady_clock::time_point now);
    std::vector<FsmEffect> on_ws_disconnected(std::chrono::steady_clock::time_point now);
    std::vector<FsmEffect> on_server_message(const ParsedServerMessage &msg,
                                             std::chrono::steady_clock::time_point now);
    std::vector<FsmEffect> on_vision_sample(const VisionSample &sample,
                                            std::chrono::steady_clock::time_point now);
    std::vector<FsmEffect> on_action_accepted(ActionKind kind, std::uint64_t attempt_id,
                                              const std::string &goal_uuid,
                                              std::chrono::steady_clock::time_point now);
    std::vector<FsmEffect> on_action_rejected(ActionKind kind, std::uint64_t attempt_id,
                                              const std::string &reason,
                                              std::chrono::steady_clock::time_point now);
    std::vector<FsmEffect> on_pick_result(std::uint64_t attempt_id, const std::string &goal_uuid,
                                          ActionTerminalStatus status,
                                          const std::string &error_code, const std::string &message,
                                          bool block_placed, bool arm_clear,
                                          std::chrono::steady_clock::time_point now);
    std::vector<FsmEffect> on_transfer_result(std::uint64_t attempt_id,
                                              const std::string &goal_uuid,
                                              ActionTerminalStatus status,
                                              const std::string &error_code,
                                              const std::string &message, bool conveyor_stopped,
                                              bool block_in_pick_zone,
                                              std::chrono::steady_clock::time_point now);
    std::vector<FsmEffect> on_load_result(std::uint64_t attempt_id, const std::string &goal_uuid,
                                          ActionTerminalStatus status,
                                          const std::string &error_code, const std::string &message,
                                          bool block_loaded, bool arm_clear,
                                          std::chrono::steady_clock::time_point now);
    std::vector<FsmEffect> on_navigate_result(ActionKind kind, std::uint64_t attempt_id,
                                              const std::string &goal_uuid,
                                              ActionTerminalStatus status,
                                              const std::string &message,
                                              std::chrono::steady_clock::time_point now);
    std::vector<FsmEffect> on_tick(std::chrono::steady_clock::time_point now);
    std::vector<FsmEffect> on_shutdown(std::chrono::steady_clock::time_point now);

  private:
    enum class PendingAdvance : std::uint8_t {
        None = 0,
        ToTransferring = 1,
        ToWaitDock = 2,
        ToLoading = 3,
        ToDelivering = 4,
        ToWaitReceipt = 5,
        ToCompleted = 6,
    };

    struct ActiveAction {
        ActionKind kind = ActionKind::None;
        std::uint64_t attempt_id = 0;
        bool accepted = false;
        std::string goal_uuid;
        std::chrono::steady_clock::time_point accept_deadline{};
        std::chrono::steady_clock::time_point stage_deadline{};
    };

    std::vector<FsmEffect> handle_task_start(const ParsedServerMessage &msg,
                                             std::chrono::steady_clock::time_point now);
    std::vector<FsmEffect> handle_task_received(const ParsedServerMessage &msg,
                                                std::chrono::steady_clock::time_point now);
    std::vector<FsmEffect> handle_task_release(const ParsedServerMessage &msg,
                                               std::chrono::steady_clock::time_point now);

    bool matches_active_result(ActionKind expected_kind, std::uint64_t attempt_id,
                               const std::string &goal_uuid, std::vector<FsmEffect> &effects) const;
    bool is_vision_fresh_and_ordered(const VisionSample &sample,
                                     std::chrono::steady_clock::time_point now,
                                     std::string &reason) const;
    bool is_dock_ready(const VisionSample &sample) const;
    void evaluate_wait_dock(std::chrono::steady_clock::time_point now,
                            std::vector<FsmEffect> &effects);
    void evaluate_loading_vision(std::chrono::steady_clock::time_point now,
                                 std::vector<FsmEffect> &effects);
    void resume_pending_advance(std::chrono::steady_clock::time_point now,
                                std::vector<FsmEffect> &effects);

    void begin_picking(std::chrono::steady_clock::time_point now, std::vector<FsmEffect> &effects);
    void begin_transferring(std::chrono::steady_clock::time_point now,
                            std::vector<FsmEffect> &effects);
    void begin_wait_dock(std::chrono::steady_clock::time_point now,
                         std::vector<FsmEffect> &effects);
    void begin_loading(std::chrono::steady_clock::time_point now, std::vector<FsmEffect> &effects);
    void begin_delivering(std::chrono::steady_clock::time_point now,
                          std::vector<FsmEffect> &effects);
    void enter_wait_receipt(std::chrono::steady_clock::time_point now,
                            std::vector<FsmEffect> &effects);
    void begin_returning(std::chrono::steady_clock::time_point now,
                         std::vector<FsmEffect> &effects);
    void enter_completed(std::chrono::steady_clock::time_point now,
                         std::vector<FsmEffect> &effects);
    void enter_error(std::string_view error_code, const std::string &message, bool cancel_active,
                     std::chrono::steady_clock::time_point now, std::vector<FsmEffect> &effects);
    void reset_to_idle(std::chrono::steady_clock::time_point now, std::vector<FsmEffect> &effects);

    void emit_status(std::vector<FsmEffect> &effects) const;
    void log_info(const std::string &msg, std::vector<FsmEffect> &effects) const;
    void log_error(const std::string &msg, std::vector<FsmEffect> &effects) const;
    std::int64_t elapsed_ms(std::chrono::steady_clock::time_point now) const;
    bool validate_start_preconditions(const std::string &kiosk_id, std::string &reason) const;

    TaskManagerConfig config_;
    bool servers_ready_ = false;
    bool ws_connected_ = false;
    bool ws_synced_ = false;
    bool shutting_down_ = false;

    TaskState state_ = TaskState::Idle;
    std::uint32_t seq_ = 0;
    std::string error_code_ = std::string(kErrorOk);
    std::string error_message_;
    std::optional<Order> active_order_;
    std::chrono::steady_clock::time_point order_started_at_{};
    std::chrono::steady_clock::time_point stage_started_at_{};
    std::chrono::steady_clock::time_point wait_dock_deadline_{};
    std::chrono::steady_clock::time_point belt_stopped_at_{};
    std::optional<std::chrono::steady_clock::time_point> dock_stable_since_;

    std::uint64_t next_attempt_id_ = 1;
    std::optional<ActiveAction> active_action_;
    PendingAdvance pending_advance_ = PendingAdvance::None;

    std::optional<VisionSample> latest_vision_;
    bool has_last_vision_stamp_ = false;
    std::int64_t last_vision_stamp_ns_ = 0;
    bool seen_vision_in_wait_dock_ = false;

    std::set<std::string> terminated_orders_;
};

} // namespace rlp::task_manager
