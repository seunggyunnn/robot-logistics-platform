#include <chrono>
#include <concepts>
#include <span>
#include <string>
#include <type_traits>
#include <vector>

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include "logistics_task_manager/task_fsm.hpp"

namespace rlp::task_manager {
namespace {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

template <typename T, typename Variant> struct IsVariantAlternative : std::false_type {};

template <typename T, typename... Ts>
struct IsVariantAlternative<T, std::variant<Ts...>>
    : std::bool_constant<(std::same_as<T, Ts> || ...)> {};

template <typename T>
concept FsmEffectAlternative = IsVariantAlternative<T, FsmEffect>::value;

TaskManagerConfig make_valid_config() {
    TaskManagerConfig cfg;
    cfg.execution_mode = "MOCK";
    cfg.ws_url = "ws://127.0.0.1:8080/ws/task";
    cfg.action_accept_timeout = 3000ms;
    cfg.picking_timeout = 30000ms;
    cfg.transferring_timeout = 15000ms;
    cfg.wait_dock_timeout = 20000ms;
    cfg.loading_timeout = 30000ms;
    cfg.delivering_timeout = 120000ms;
    cfg.returning_timeout = 120000ms;
    cfg.vision_frame_id = "workcell";
    cfg.vision_max_age = 500ms;
    cfg.vision_max_future_skew = 100ms;
    cfg.dock_hold = 1000ms;

    cfg.destinations["KIOSK_A"] = DestinationPose{
        .frame_id = "map", .x = 2.0, .y = 1.0, .z = 0.0, .qx = 0.0, .qy = 0.0, .qz = 0.0,
        .qw = 1.0, .valid = true};
    cfg.destinations["LOADING_STATION"] = DestinationPose{
        .frame_id = "map", .x = 0.0, .y = 0.0, .z = 0.0, .qx = 0.0, .qy = 0.0, .qz = 0.0,
        .qw = 1.0, .valid = true};
    return cfg;
}

VisionSample make_vision_sample(Clock::time_point now, std::int64_t stamp_ns,
                                const std::string &color = "RED", bool dock_ok = true) {
    return VisionSample{
        .received_at = now,
        .stamp = std::chrono::nanoseconds{stamp_ns},
        .ros_now = std::chrono::nanoseconds{stamp_ns},
        .frame_id = "workcell",
        .block_detected = true,
        .color = color,
        .block_in_pick_zone = true,
        .block_position_valid = true,
        .dock_pose_valid = dock_ok,
        .dock_aligned = dock_ok,
        .robot_stopped = dock_ok,
    };
}

template <FsmEffectAlternative T>
std::vector<T> collect_effects(std::span<const FsmEffect> effects) {
    std::vector<T> out;
    for (const auto &ef : effects) {
        if (const auto *ptr = std::get_if<T>(&ef)) {
            out.push_back(*ptr);
        }
    }
    return out;
}

ParsedServerMessage make_task_start(const std::string &order_id,
                                    const std::string &kiosk_id = "KIOSK_A",
                                    const std::string &color = "RED") {
    return ParsedServerMessage{
        .type = ServerMessageType::TaskStart,
        .order_id = order_id,
        .kiosk_id = kiosk_id,
        .color = color,
        .request_id = "",
        .error_code = "",
        .message = "",
        .parse_error = "",
    };
}

ParsedServerMessage make_task_received(const std::string &order_id,
                                       const std::string &kiosk_id = "KIOSK_A") {
    return ParsedServerMessage{
        .type = ServerMessageType::TaskReceived,
        .order_id = order_id,
        .kiosk_id = kiosk_id,
        .color = "",
        .request_id = "",
        .error_code = "",
        .message = "",
        .parse_error = "",
    };
}

ParsedServerMessage make_task_release(const std::string &order_id) {
    return ParsedServerMessage{
        .type = ServerMessageType::TaskRelease,
        .order_id = order_id,
        .kiosk_id = "",
        .color = "",
        .request_id = "",
        .error_code = "",
        .message = "",
        .parse_error = "",
    };
}

TEST(TaskFsmTest, JsonParseAndSerializeContractV1) {
    const auto start = parse_server_frame(
        R"({"v":1,"type":"task.start","kiosk_id":"KIOSK_A","order_id":"O-001","color":"RED"})");
    EXPECT_EQ(start.type, ServerMessageType::TaskStart);
    EXPECT_EQ(start.order_id, "O-001");

    const auto bad = parse_server_frame(
        R"({"v":1,"type":"task.start","kiosk_id":"KIOSK_A","order_id":"O-001","color":"YELLOW"})");
    EXPECT_EQ(bad.type, ServerMessageType::Invalid);

    const TaskStatusSnapshot snap{.order_id = "O-001",
                                  .kiosk_id = "KIOSK_A",
                                  .color = "RED",
                                  .seq = 1,
                                  .state = TaskState::Picking,
                                  .error_code = "OK",
                                  .message = ""};
    const auto serialized = nlohmann::json::parse(serialize_task_status(snap));
    EXPECT_EQ(serialized["v"], 1);
    EXPECT_EQ(serialized["type"], "task.status");
    EXPECT_EQ(serialized["seq"], 1);
    EXPECT_EQ(serialized["state"], "PICKING");
}

TEST(TaskFsmTest, FullNormalOrderFlowWithParityAndRelease) {
    auto t = Clock::now();
    TaskFsm fsm(make_valid_config());
    fsm.set_servers_ready(true);
    EXPECT_EQ(collect_effects<SendWsStatusEffect>(fsm.on_ws_connected(t)).size(), 1U);

    auto ef = fsm.on_server_message(make_task_start("O-001"), t);
    ASSERT_EQ(fsm.state(), TaskState::Picking);
    ASSERT_EQ(fsm.seq(), 1U);
    auto picks = collect_effects<SendPickAndPlaceGoalEffect>(ef);
    ASSERT_EQ(picks.size(), 1U);
    const auto pick_attempt = picks[0].attempt_id;

    // WS and ROS status must emit matching seq.
    auto ws_statuses = collect_effects<SendWsStatusEffect>(ef);
    auto ros_statuses = collect_effects<PublishRosStatusEffect>(ef);
    ASSERT_EQ(ws_statuses.size(), 1U);
    ASSERT_EQ(ros_statuses.size(), 1U);
    EXPECT_EQ(ws_statuses[0].snapshot, ros_statuses[0].snapshot);

    (void)fsm.on_action_accepted(ActionKind::PickAndPlace, pick_attempt, "uuid-1", t);
    ef = fsm.on_pick_result(pick_attempt, "uuid-1", ActionTerminalStatus::Succeeded, "OK", "", true,
                            true, t);
    ASSERT_EQ(fsm.state(), TaskState::Transferring);
    ASSERT_EQ(fsm.seq(), 2U);
    auto transfers = collect_effects<SendTransferGoalEffect>(ef);
    ASSERT_EQ(transfers.size(), 1U);
    const auto transfer_attempt = transfers[0].attempt_id;

    (void)fsm.on_action_accepted(ActionKind::Transfer, transfer_attempt, "uuid-2", t);
    ef = fsm.on_transfer_result(transfer_attempt, "uuid-2", ActionTerminalStatus::Succeeded, "OK",
                                "", true, true, t);
    ASSERT_EQ(fsm.state(), TaskState::WaitDock);
    ASSERT_EQ(fsm.seq(), 3U);

    // Hold valid dock sample for 1000ms.
    t += 100ms;
    (void)fsm.on_vision_sample(make_vision_sample(t, 1000000000LL), t);
    EXPECT_EQ(fsm.state(), TaskState::WaitDock);
    t += 400ms;
    (void)fsm.on_vision_sample(make_vision_sample(t, 1400000000LL), t);
    EXPECT_EQ(fsm.state(), TaskState::WaitDock);
    t += 400ms;
    (void)fsm.on_vision_sample(make_vision_sample(t, 1800000000LL), t);
    EXPECT_EQ(fsm.state(), TaskState::WaitDock);
    t += 250ms;
    ef = fsm.on_vision_sample(make_vision_sample(t, 2050000000LL), t);
    ASSERT_EQ(fsm.state(), TaskState::Loading);
    ASSERT_EQ(fsm.seq(), 4U);
    auto loads = collect_effects<SendLoadGoalEffect>(ef);
    ASSERT_EQ(loads.size(), 1U);
    const auto load_attempt = loads[0].attempt_id;

    (void)fsm.on_action_accepted(ActionKind::Load, load_attempt, "uuid-3", t);
    t += 200ms;
    (void)fsm.on_vision_sample(make_vision_sample(t, 2250000000LL), t);
    ef = fsm.on_load_result(load_attempt, "uuid-3", ActionTerminalStatus::Succeeded, "OK", "", true,
                            true, t);
    ASSERT_EQ(fsm.state(), TaskState::Delivering);
    ASSERT_EQ(fsm.seq(), 5U);
    auto navs = collect_effects<SendNavigateGoalEffect>(ef);
    ASSERT_EQ(navs.size(), 1U);
    EXPECT_EQ(navs[0].destination_id, "KIOSK_A");
    const auto deliver_attempt = navs[0].attempt_id;

    (void)fsm.on_action_accepted(ActionKind::NavigateDeliver, deliver_attempt, "uuid-4", t);
    ef = fsm.on_navigate_result(ActionKind::NavigateDeliver, deliver_attempt, "uuid-4",
                                ActionTerminalStatus::Succeeded, "", t);
    ASSERT_EQ(fsm.state(), TaskState::WaitReceipt);
    ASSERT_EQ(fsm.seq(), 6U);

    // Wait indefinitely in WAIT_RECEIPT without auto-returning.
    t += 600s;
    ef = fsm.on_tick(t);
    EXPECT_TRUE(ef.empty());
    EXPECT_EQ(fsm.state(), TaskState::WaitReceipt);

    // Wrong kiosk or order does not disrupt active order.
    ef = fsm.on_server_message(make_task_received("O-999"), t);
    auto errs = collect_effects<SendWsErrorEffect>(ef);
    ASSERT_EQ(errs.size(), 1U);
    EXPECT_EQ(errs[0].error_code, "ORDER_MISMATCH");
    EXPECT_EQ(fsm.state(), TaskState::WaitReceipt);

    ef = fsm.on_server_message(make_task_received("O-001"), t);
    ASSERT_EQ(fsm.state(), TaskState::Returning);
    ASSERT_EQ(fsm.seq(), 7U);
    auto ret_navs = collect_effects<SendNavigateGoalEffect>(ef);
    ASSERT_EQ(ret_navs.size(), 1U);
    EXPECT_EQ(ret_navs[0].destination_id, "LOADING_STATION");
    const auto return_attempt = ret_navs[0].attempt_id;

    // Duplicate task.received only replies with current status, no second goal.
    ef = fsm.on_server_message(make_task_received("O-001"), t);
    EXPECT_EQ(collect_effects<SendNavigateGoalEffect>(ef).size(), 0U);
    EXPECT_EQ(collect_effects<SendWsStatusEffect>(ef).size(), 1U);

    (void)fsm.on_action_accepted(ActionKind::NavigateReturn, return_attempt, "uuid-5", t);
    ef = fsm.on_navigate_result(ActionKind::NavigateReturn, return_attempt, "uuid-5",
                                ActionTerminalStatus::Succeeded, "", t);
    ASSERT_EQ(fsm.state(), TaskState::Completed);
    ASSERT_EQ(fsm.seq(), 8U);

    // Remains COMPLETED until task.release arrives.
    ef = fsm.on_server_message(make_task_release("O-001"), t);
    ASSERT_EQ(fsm.state(), TaskState::Idle);
    ASSERT_EQ(fsm.seq(), 0U);
    EXPECT_FALSE(fsm.active_order().has_value());
}

TEST(TaskFsmTest, RejectsNotReadyWhenModeOrPoseOrServersInvalid) {
    const auto t = Clock::now();

    // Empty mode.
    {
        auto cfg = make_valid_config();
        cfg.execution_mode = "";
        TaskFsm fsm(cfg);
        fsm.set_servers_ready(true);
        const auto ef = fsm.on_server_message(make_task_start("O-001"), t);
        const auto errs = collect_effects<SendWsErrorEffect>(ef);
        ASSERT_EQ(errs.size(), 1U);
        EXPECT_EQ(errs[0].error_code, "NOT_READY");
        EXPECT_EQ(fsm.state(), TaskState::Idle);
    }

    // TWIN mode must never control hardware.
    {
        auto cfg = make_valid_config();
        cfg.execution_mode = "TWIN";
        TaskFsm fsm(cfg);
        fsm.set_servers_ready(true);
        const auto ef = fsm.on_server_message(make_task_start("O-001"), t);
        ASSERT_EQ(collect_effects<SendWsErrorEffect>(ef)[0].error_code, "NOT_READY");
    }

    // Invalid destination pose.
    {
        auto cfg = make_valid_config();
        cfg.destinations["KIOSK_A"].valid = false;
        TaskFsm fsm(cfg);
        fsm.set_servers_ready(true);
        const auto ef = fsm.on_server_message(make_task_start("O-001"), t);
        ASSERT_EQ(collect_effects<SendWsErrorEffect>(ef)[0].error_code, "NOT_READY");
    }

    // Action servers not ready.
    {
        TaskFsm fsm(make_valid_config());
        fsm.set_servers_ready(false);
        const auto ef = fsm.on_server_message(make_task_start("O-001"), t);
        ASSERT_EQ(collect_effects<SendWsErrorEffect>(ef)[0].error_code, "NOT_READY");
    }
}

TEST(TaskFsmTest, DuplicateTaskStartBusyAndReconnectSyncHold) {
    const auto t = Clock::now();
    TaskFsm fsm(make_valid_config());
    fsm.set_servers_ready(true);
    (void)fsm.on_ws_connected(t);

    auto ef = fsm.on_server_message(make_task_start("O-001"), t);
    const auto attempt = collect_effects<SendPickAndPlaceGoalEffect>(ef)[0].attempt_id;
    (void)fsm.on_action_accepted(ActionKind::PickAndPlace, attempt, "uuid-1", t);

    // Different order returns BUSY.
    ef = fsm.on_server_message(make_task_start("O-002"), t);
    ASSERT_EQ(collect_effects<SendWsErrorEffect>(ef)[0].error_code, "BUSY");

    // Same order returns status without re-issuing Goal.
    ef = fsm.on_server_message(make_task_start("O-001"), t);
    EXPECT_EQ(collect_effects<SendPickAndPlaceGoalEffect>(ef).size(), 0U);
    EXPECT_EQ(collect_effects<SendWsStatusEffect>(ef).size(), 1U);

    // Disconnect WS -> Pick succeeds -> must hold before starting Transfer.
    (void)fsm.on_ws_disconnected(t);
    ef = fsm.on_pick_result(attempt, "uuid-1", ActionTerminalStatus::Succeeded, "OK", "", true,
                            true, t);
    EXPECT_EQ(fsm.state(), TaskState::Picking);
    EXPECT_EQ(collect_effects<SendTransferGoalEffect>(ef).size(), 0U);

    // Reconnect WS -> sends PICKING -> server sends task.start sync -> resumes TRANSFERRING.
    ef = fsm.on_ws_connected(t);
    ASSERT_EQ(collect_effects<SendWsStatusEffect>(ef)[0].snapshot.state, TaskState::Picking);
    ef = fsm.on_server_message(make_task_start("O-001"), t);
    EXPECT_EQ(fsm.state(), TaskState::Transferring);
    EXPECT_EQ(collect_effects<SendTransferGoalEffect>(ef).size(), 1U);
}

TEST(TaskFsmTest, IgnoresStaleCallbacksAndCatchesMissingConfirmations) {
    const auto t = Clock::now();
    TaskFsm fsm(make_valid_config());
    fsm.set_servers_ready(true);
    (void)fsm.on_ws_connected(t);

    auto ef = fsm.on_server_message(make_task_start("O-001"), t);
    const auto attempt = collect_effects<SendPickAndPlaceGoalEffect>(ef)[0].attempt_id;
    (void)fsm.on_action_accepted(ActionKind::PickAndPlace, attempt, "uuid-real", t);

    // Mismatched attempt_id and mismatched uuid must be ignored.
    (void)fsm.on_pick_result(attempt + 1, "uuid-real", ActionTerminalStatus::Succeeded, "OK", "",
                             true, true, t);
    EXPECT_EQ(fsm.state(), TaskState::Picking);
    (void)fsm.on_pick_result(attempt, "uuid-old", ActionTerminalStatus::Succeeded, "OK", "", true,
                             true, t);
    EXPECT_EQ(fsm.state(), TaskState::Picking);

    // Contradictory confirmation (arm_clear=false with SUCCEEDED) -> RESULT_UNKNOWN.
    ef = fsm.on_pick_result(attempt, "uuid-real", ActionTerminalStatus::Succeeded, "OK", "", true,
                            false, t);
    EXPECT_EQ(fsm.state(), TaskState::Error);
    const auto statuses = collect_effects<SendWsStatusEffect>(ef);
    ASSERT_EQ(statuses.size(), 1U);
    EXPECT_EQ(statuses[0].snapshot.error_code, "RESULT_UNKNOWN");
}

TEST(TaskFsmTest, VisionRejectsWrongColorOrExpiredAndCancelsLoadingOnDockLoss) {
    auto t = Clock::now();
    TaskFsm fsm(make_valid_config());
    fsm.set_servers_ready(true);
    (void)fsm.on_ws_connected(t);

    auto ef = fsm.on_server_message(make_task_start("O-001", "KIOSK_A", "RED"), t);
    const auto pick_attempt = collect_effects<SendPickAndPlaceGoalEffect>(ef)[0].attempt_id;
    (void)fsm.on_action_accepted(ActionKind::PickAndPlace, pick_attempt, "u1", t);
    ef = fsm.on_pick_result(pick_attempt, "u1", ActionTerminalStatus::Succeeded, "OK", "", true,
                            true, t);

    // Pre-stop sample before Transfer finishes must not count.
    (void)fsm.on_vision_sample(make_vision_sample(t, 500000000LL), t);

    const auto transfer_attempt = collect_effects<SendTransferGoalEffect>(ef)[0].attempt_id;
    (void)fsm.on_action_accepted(ActionKind::Transfer, transfer_attempt, "u2", t);
    t += 100ms;
    (void)fsm.on_transfer_result(transfer_attempt, "u2", ActionTerminalStatus::Succeeded, "OK", "",
                                 true, true, t);
    ASSERT_EQ(fsm.state(), TaskState::WaitDock);

    // Wrong color sample must not advance.
    t += 100ms;
    (void)fsm.on_vision_sample(make_vision_sample(t, 600000000LL, "BLUE", true), t);
    t += 1200ms;
    (void)fsm.on_tick(t);
    EXPECT_EQ(fsm.state(), TaskState::WaitDock);

    // Valid RED sample held for >=1000ms advances to LOADING.
    (void)fsm.on_vision_sample(make_vision_sample(t, 1800000000LL, "RED", true), t);
    t += 400ms;
    (void)fsm.on_vision_sample(make_vision_sample(t, 2200000000LL, "RED", true), t);
    t += 400ms;
    (void)fsm.on_vision_sample(make_vision_sample(t, 2600000000LL, "RED", true), t);
    t += 250ms;
    ef = fsm.on_vision_sample(make_vision_sample(t, 2850000000LL, "RED", true), t);
    ASSERT_EQ(fsm.state(), TaskState::Loading);
    const auto load_attempt = collect_effects<SendLoadGoalEffect>(ef)[0].attempt_id;
    (void)fsm.on_action_accepted(ActionKind::Load, load_attempt, "u3", t);

    // Dock alignment lost during LOADING -> immediately cancel goal and enter ERROR(DOCK_INVALID).
    t += 100ms;
    ef = fsm.on_vision_sample(make_vision_sample(t, 2950000000LL, "RED", false), t);
    EXPECT_EQ(fsm.state(), TaskState::Error);
    const auto cancels = collect_effects<CancelActiveGoalEffect>(ef);
    ASSERT_EQ(cancels.size(), 1U);
    EXPECT_EQ(cancels[0].attempt_id, load_attempt);
    EXPECT_EQ(fsm.snapshot().error_code, "DOCK_INVALID");
}

TEST(TaskFsmTest, TimeoutsTriggerCancelAndIgnoreLateSuccessAndShutdownCancels) {
    auto t = Clock::now();
    TaskFsm fsm(make_valid_config());
    fsm.set_servers_ready(true);
    (void)fsm.on_ws_connected(t);

    auto ef = fsm.on_server_message(make_task_start("O-001"), t);
    const auto attempt = collect_effects<SendPickAndPlaceGoalEffect>(ef)[0].attempt_id;

    // Accept timeout after 3000ms.
    t += 3001ms;
    ef = fsm.on_tick(t);
    EXPECT_EQ(fsm.state(), TaskState::Error);
    EXPECT_EQ(fsm.snapshot().error_code, "TIMEOUT");
    ASSERT_EQ(collect_effects<CancelActiveGoalEffect>(ef).size(), 1U);

    // Late success callback must be ignored.
    ef = fsm.on_pick_result(attempt, "late-uuid", ActionTerminalStatus::Succeeded, "OK", "", true,
                            true, t);
    EXPECT_EQ(fsm.state(), TaskState::Error);
    EXPECT_EQ(collect_effects<SendTransferGoalEffect>(ef).size(), 0U);

    // Shutdown cancels active goal in a fresh FSM.
    TaskFsm fsm2(make_valid_config());
    fsm2.set_servers_ready(true);
    (void)fsm2.on_ws_connected(t);
    ef = fsm2.on_server_message(make_task_start("O-002"), t);
    const auto attempt2 = collect_effects<SendPickAndPlaceGoalEffect>(ef)[0].attempt_id;
    (void)fsm2.on_action_accepted(ActionKind::PickAndPlace, attempt2, "u-shut", t);

    ef = fsm2.on_shutdown(t);
    const auto cancels = collect_effects<CancelActiveGoalEffect>(ef);
    ASSERT_EQ(cancels.size(), 1U);
    EXPECT_EQ(cancels[0].goal_uuid, "u-shut");
}

// Drives one order from task.start up to WAIT_DOCK with every device confirmation valid.
void reach_wait_dock(TaskFsm &fsm, const std::string &order_id, Clock::time_point t) {
    auto ef = fsm.on_server_message(make_task_start(order_id), t);
    const auto pick = collect_effects<SendPickAndPlaceGoalEffect>(ef).at(0).attempt_id;
    (void)fsm.on_action_accepted(ActionKind::PickAndPlace, pick, "pick-" + order_id, t);
    ef = fsm.on_pick_result(pick, "pick-" + order_id, ActionTerminalStatus::Succeeded, "OK", "",
                            true, true, t);
    const auto transfer = collect_effects<SendTransferGoalEffect>(ef).at(0).attempt_id;
    (void)fsm.on_action_accepted(ActionKind::Transfer, transfer, "xfer-" + order_id, t);
    (void)fsm.on_transfer_result(transfer, "xfer-" + order_id, ActionTerminalStatus::Succeeded,
                                 "OK", "", true, true, t);
}

// Completes one whole order (start -> release). stamp_ns must keep increasing across orders.
void complete_order(TaskFsm &fsm, const std::string &order_id, Clock::time_point &t,
                    std::int64_t &stamp_ns) {
    reach_wait_dock(fsm, order_id, t);
    t += 10ms;
    stamp_ns += 1'000'000'000LL;
    (void)fsm.on_vision_sample(make_vision_sample(t, stamp_ns), t);
    t += 1000ms;
    stamp_ns += 1'000'000'000LL;
    auto ef = fsm.on_vision_sample(make_vision_sample(t, stamp_ns), t);
    const auto load = collect_effects<SendLoadGoalEffect>(ef).at(0).attempt_id;
    (void)fsm.on_action_accepted(ActionKind::Load, load, "load-" + order_id, t);
    ef = fsm.on_load_result(load, "load-" + order_id, ActionTerminalStatus::Succeeded, "OK", "",
                            true, true, t);
    const auto deliver = collect_effects<SendNavigateGoalEffect>(ef).at(0).attempt_id;
    (void)fsm.on_action_accepted(ActionKind::NavigateDeliver, deliver, "nav-" + order_id, t);
    (void)fsm.on_navigate_result(ActionKind::NavigateDeliver, deliver, "nav-" + order_id,
                                 ActionTerminalStatus::Succeeded, "", t);
    ef = fsm.on_server_message(make_task_received(order_id), t);
    const auto back = collect_effects<SendNavigateGoalEffect>(ef).at(0).attempt_id;
    (void)fsm.on_action_accepted(ActionKind::NavigateReturn, back, "ret-" + order_id, t);
    (void)fsm.on_navigate_result(ActionKind::NavigateReturn, back, "ret-" + order_id,
                                 ActionTerminalStatus::Succeeded, "", t);
    (void)fsm.on_server_message(make_task_release(order_id), t);
}

TEST(TaskFsmTest, FinishedOrderCannotRestartAndHistoryStaysBounded) {
    auto t = Clock::now();
    std::int64_t stamp_ns = 0;
    TaskFsm fsm(make_valid_config());
    fsm.set_servers_ready(true);
    (void)fsm.on_ws_connected(t);

    complete_order(fsm, "O-0", t, stamp_ns);
    ASSERT_EQ(fsm.state(), TaskState::Idle);
    auto ef = fsm.on_server_message(make_task_start("O-0"), t);
    EXPECT_EQ(collect_effects<SendWsErrorEffect>(ef).at(0).error_code, "INVALID_STATE");
    EXPECT_EQ(fsm.state(), TaskState::Idle);

    // Push the history past its cap: the oldest id is forgotten, the newest is still blocked.
    constexpr std::size_t kExtraOrders = kMaxTerminatedOrderHistory + 5;
    for (std::size_t i = 1; i <= kExtraOrders; ++i) {
        complete_order(fsm, "O-" + std::to_string(i), t, stamp_ns);
        ASSERT_EQ(fsm.state(), TaskState::Idle);
    }
    ef = fsm.on_server_message(make_task_start("O-" + std::to_string(kExtraOrders)), t);
    EXPECT_EQ(collect_effects<SendWsErrorEffect>(ef).at(0).error_code, "INVALID_STATE");
    ef = fsm.on_server_message(make_task_start("O-0"), t);
    EXPECT_EQ(fsm.state(), TaskState::Picking);
    EXPECT_EQ(collect_effects<SendPickAndPlaceGoalEffect>(ef).size(), 1U);
}

TEST(TaskFsmTest, VisionWithBadTimestampsNeverReachesLoading) {
    auto t = Clock::now();
    TaskFsm fsm(make_valid_config());
    fsm.set_servers_ready(true);
    (void)fsm.on_ws_connected(t);
    reach_wait_dock(fsm, "O-1", t);
    ASSERT_EQ(fsm.state(), TaskState::WaitDock);

    // Non-positive capture time, a capture far in the future, and a stale capture are all
    // rejected, so holding them for longer than dock_hold must not start LOADING.
    auto non_positive = make_vision_sample(t + 10ms, 0);
    auto future = make_vision_sample(t + 10ms, 5'000'000'000LL);
    future.ros_now = std::chrono::nanoseconds{1'000'000'000LL};
    auto stale = make_vision_sample(t + 10ms, 1'000'000'000LL);
    stale.ros_now = std::chrono::nanoseconds{9'000'000'000LL};
    for (const auto &sample : {non_positive, future, stale}) {
        t += 10ms;
        (void)fsm.on_vision_sample(sample, t);
        t += 1500ms;
        (void)fsm.on_tick(t);
        EXPECT_EQ(fsm.state(), TaskState::WaitDock);
    }
}

} // namespace
} // namespace rlp::task_manager
