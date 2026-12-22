#include "logistics_task_manager/task_manager.hpp"

#include <algorithm>
#include <chrono>
#include <utility>

namespace rlp::task_manager {
namespace {

using namespace std::chrono_literals;

ActionTerminalStatus map_result_code(rclcpp_action::ResultCode code) {
    using enum rclcpp_action::ResultCode;
    switch (code) {
    case SUCCEEDED:
        return ActionTerminalStatus::Succeeded;
    case ABORTED:
        return ActionTerminalStatus::Aborted;
    case CANCELED:
        return ActionTerminalStatus::Canceled;
    case UNKNOWN:
        return ActionTerminalStatus::Unknown;
    }
    return ActionTerminalStatus::Unknown;
}

} // namespace

TaskManagerNode::TaskManagerNode(const rclcpp::NodeOptions &options)
    : rclcpp::Node("task_manager", options), config_(load_config()),
      fsm_(std::make_unique<TaskFsm>(config_)) {
    rclcpp::QoS task_qos(rclcpp::KeepLast(1));
    task_qos.reliable();
    task_qos.transient_local();
    task_status_pub_ = this->create_publisher<TaskStatusMsg>("/logistics/task/status", task_qos);

    rclcpp::QoS vision_qos(rclcpp::KeepLast(1));
    vision_qos.best_effort();
    vision_qos.durability_volatile();
    vision_sub_ = this->create_subscription<VisionStatusMsg>(
        "/logistics/vision/status", vision_qos,
        [this](const VisionStatusMsg::SharedPtr msg) { on_vision_msg(msg); });

    pick_client_ =
        rclcpp_action::create_client<PickAndPlace>(this, "/logistics/so_arm/pick_and_place");
    transfer_client_ =
        rclcpp_action::create_client<Transfer>(this, "/logistics/conveyor/transfer");
    load_client_ = rclcpp_action::create_client<Load>(this, "/logistics/dobot/load");
    nav_client_ = rclcpp_action::create_client<NavigateToPose>(this, "/navigate_to_pose");

    WebSocketCallbacks callbacks{
        .on_connected = [this] { enqueue_ws_event(WsEvent::Kind::Connected, ""); },
        .on_disconnected =
            [this](const std::string &reason) {
                enqueue_ws_event(WsEvent::Kind::Disconnected, reason);
            },
        .on_message =
            [this](const std::string &payload) {
                enqueue_ws_event(WsEvent::Kind::Message, payload);
            },
        .on_error =
            [this](const std::string &err) { enqueue_ws_event(WsEvent::Kind::Error, err); },
    };

    ws_client_ = std::make_unique<WebSocketClient>(config_.ws_url, config_.reconnect_interval,
                                                   std::move(callbacks));
    if (!ws_client_->start()) {
        RCLCPP_ERROR(this->get_logger(), "[%s] WebSocket 클라이언트 시작 실패: %s",
                     config_.execution_mode.c_str(), config_.ws_url.c_str());
    }

    tick_timer_ = this->create_wall_timer(std::max(10ms, config_.tick_interval),
                                          [this] { on_tick(); });

    RCLCPP_INFO(this->get_logger(), "Task Manager 초기화 완료 (mode=%s, ws=%s)",
                config_.execution_mode.empty() ? "UNSET" : config_.execution_mode.c_str(),
                config_.ws_url.c_str());
}

TaskManagerNode::~TaskManagerNode() { shutdown(); }

void TaskManagerNode::shutdown() {
    if (shutdown_done_) {
        return;
    }
    shutdown_done_ = true;
    if (tick_timer_) {
        tick_timer_->cancel();
    }
    if (fsm_) {
        apply_effects(fsm_->on_shutdown(std::chrono::steady_clock::now()));
    }
    if (ws_client_) {
        ws_client_->stop();
    }
}

// Out-of-range timing parameters are clamped (with a warning) instead of trusted: a negative
// or absurdly large value would otherwise disable a safety timeout or overflow later math.
std::chrono::milliseconds TaskManagerNode::read_duration_ms(const std::string &name,
                                                            std::chrono::milliseconds default_value,
                                                            std::chrono::milliseconds min_value,
                                                            std::chrono::milliseconds max_value) {
    const auto raw = this->declare_parameter<std::int64_t>(name, default_value.count());
    const auto clamped = std::clamp<std::int64_t>(raw, min_value.count(), max_value.count());
    if (clamped != raw) {
        RCLCPP_WARN(this->get_logger(), "파라미터 %s=%ld 가 허용 범위(%ld~%ld ms)를 벗어나 %ld로 보정",
                    name.c_str(), static_cast<long>(raw), static_cast<long>(min_value.count()),
                    static_cast<long>(max_value.count()), static_cast<long>(clamped));
    }
    return std::chrono::milliseconds{clamped};
}

TaskManagerConfig TaskManagerNode::load_config() {
    constexpr auto kMaxTimeout = std::chrono::milliseconds{3600000};
    TaskManagerConfig cfg;
    cfg.execution_mode = this->declare_parameter<std::string>("execution_mode", "");
    cfg.ws_url = this->declare_parameter<std::string>("ws_url", "ws://127.0.0.1:8080/ws/task");
    cfg.reconnect_interval = read_duration_ms("reconnect_interval_ms", 2000ms, 10ms, kMaxTimeout);
    cfg.tick_interval = read_duration_ms("tick_interval_ms", 50ms, 10ms, 10000ms);
    cfg.action_accept_timeout =
        read_duration_ms("action_accept_timeout_ms", 3000ms, 10ms, kMaxTimeout);
    cfg.picking_timeout = read_duration_ms("picking_timeout_ms", 30000ms, 10ms, kMaxTimeout);
    cfg.transferring_timeout =
        read_duration_ms("transferring_timeout_ms", 15000ms, 10ms, kMaxTimeout);
    cfg.wait_dock_timeout = read_duration_ms("wait_dock_timeout_ms", 20000ms, 10ms, kMaxTimeout);
    cfg.loading_timeout = read_duration_ms("loading_timeout_ms", 30000ms, 10ms, kMaxTimeout);
    cfg.delivering_timeout =
        read_duration_ms("delivering_timeout_ms", 120000ms, 10ms, kMaxTimeout);
    cfg.returning_timeout = read_duration_ms("returning_timeout_ms", 120000ms, 10ms, kMaxTimeout);
    cfg.vision_frame_id = this->declare_parameter<std::string>("vision_frame_id", "workcell");
    cfg.vision_max_age = read_duration_ms("vision_max_age_ms", 500ms, 10ms, 60000ms);
    cfg.vision_max_future_skew = read_duration_ms("vision_max_future_skew_ms", 100ms, 0ms, 10000ms);
    cfg.dock_hold = read_duration_ms("dock_hold_ms", 1000ms, 0ms, 60000ms);
    cfg.require_block_position_valid =
        this->declare_parameter<bool>("require_block_position_valid", false);

    const auto dest_ids = this->declare_parameter<std::vector<std::string>>(
        "destination_ids", std::vector<std::string>{"KIOSK_A", "LOADING_STATION"});
    for (const std::string &id : dest_ids) {
        const std::string prefix = "destinations." + id + ".";
        DestinationPose pose{
            .frame_id = this->declare_parameter<std::string>(prefix + "frame_id", "map"),
            .x = this->declare_parameter<double>(prefix + "x", 0.0),
            .y = this->declare_parameter<double>(prefix + "y", 0.0),
            .z = this->declare_parameter<double>(prefix + "z", 0.0),
            .qx = this->declare_parameter<double>(prefix + "qx", 0.0),
            .qy = this->declare_parameter<double>(prefix + "qy", 0.0),
            .qz = this->declare_parameter<double>(prefix + "qz", 0.0),
            .qw = this->declare_parameter<double>(prefix + "qw", 1.0),
            .valid = this->declare_parameter<bool>(prefix + "valid", false),
        };
        cfg.destinations.emplace(id, std::move(pose));
    }
    return cfg;
}

bool TaskManagerNode::are_action_servers_ready() const {
    return pick_client_->action_server_is_ready() && transfer_client_->action_server_is_ready() &&
           load_client_->action_server_is_ready() && nav_client_->action_server_is_ready();
}

void TaskManagerNode::enqueue_ws_event(WsEvent::Kind kind, std::string text) {
    const std::scoped_lock lock(ws_mutex_);
    ws_queue_.push_back(WsEvent{.kind = kind, .text = std::move(text)});
}

void TaskManagerNode::on_tick() {
    if (shutdown_done_) {
        return;
    }

    std::deque<WsEvent> events;
    {
        const std::scoped_lock lock(ws_mutex_);
        events.swap(ws_queue_);
    }

    fsm_->set_servers_ready(are_action_servers_ready());
    const auto now = std::chrono::steady_clock::now();

    for (const auto &ev : events) {
        using enum WsEvent::Kind;
        switch (ev.kind) {
        case Connected:
            apply_effects(fsm_->on_ws_connected(now));
            break;
        case Disconnected:
            apply_effects(fsm_->on_ws_disconnected(now));
            break;
        case Message:
            apply_effects(fsm_->on_server_message(parse_server_frame(ev.text), now));
            break;
        case Error:
            RCLCPP_WARN(this->get_logger(), "[WS] %s", ev.text.c_str());
            break;
        }
    }

    apply_effects(fsm_->on_tick(std::chrono::steady_clock::now()));
}

void TaskManagerNode::on_vision_msg(const VisionStatusMsg::SharedPtr msg) {
    if (shutdown_done_ || !msg) {
        return;
    }
    const auto now = std::chrono::steady_clock::now();
    VisionSample sample{
        .received_at = now,
        .stamp = std::chrono::nanoseconds{rclcpp::Time(msg->header.stamp).nanoseconds()},
        .ros_now = std::chrono::nanoseconds{this->now().nanoseconds()},
        .frame_id = msg->header.frame_id,
        .block_detected = msg->block_detected,
        .color = msg->color,
        .block_in_pick_zone = msg->block_in_pick_zone,
        .block_position_valid = msg->block_position_valid,
        .dock_pose_valid = msg->dock_pose_valid,
        .dock_aligned = msg->dock_aligned,
        .robot_stopped = msg->robot_stopped,
    };

    fsm_->set_servers_ready(are_action_servers_ready());
    apply_effects(fsm_->on_vision_sample(sample, now));
}

void TaskManagerNode::apply_effects(std::span<const FsmEffect> effects) {
    const auto visitor = Overloaded{
        [this](const SendWsStatusEffect &ws_status) {
            if (ws_client_) {
                ws_client_->send(serialize_task_status(ws_status.snapshot));
            }
        },
        [this](const SendWsErrorEffect &ws_error) {
            if (ws_client_) {
                ws_client_->send(serialize_error_frame(ws_error.order_id, ws_error.error_code,
                                                       ws_error.message, ws_error.request_id));
            }
        },
        [this](const PublishRosStatusEffect &ros_status) {
            TaskStatusMsg msg;
            msg.header.stamp = this->now();
            msg.header.frame_id = "";
            msg.order_id = ros_status.snapshot.order_id;
            msg.kiosk_id = ros_status.snapshot.kiosk_id;
            msg.color = ros_status.snapshot.color;
            msg.seq = ros_status.snapshot.seq;
            msg.state = std::string(to_string(ros_status.snapshot.state));
            msg.error_code = ros_status.snapshot.error_code;
            msg.message = ros_status.snapshot.message;
            task_status_pub_->publish(msg);
        },
        [this](const SendPickAndPlaceGoalEffect &pick) { send_pick_goal(pick); },
        [this](const SendTransferGoalEffect &transfer) { send_transfer_goal(transfer); },
        [this](const SendLoadGoalEffect &load) { send_load_goal(load); },
        [this](const SendNavigateGoalEffect &nav) { send_navigate_goal(nav); },
        [this](const CancelActiveGoalEffect &cancel) { cancel_goal(cancel); },
        [this](const LogEventEffect &log) {
            if (log.is_error) {
                RCLCPP_ERROR(this->get_logger(), "[%s] %s", config_.execution_mode.c_str(),
                             log.message.c_str());
            } else {
                RCLCPP_INFO(this->get_logger(), "[%s] %s", config_.execution_mode.c_str(),
                            log.message.c_str());
            }
        },
    };

    for (const auto &effect : effects) {
        std::visit(visitor, effect);
    }
}

void TaskManagerNode::clear_active_handles() {
    pick_handle_.reset();
    transfer_handle_.reset();
    load_handle_.reset();
    nav_handle_.reset();
}

// Every Action callback below first checks shutdown_done_: after shutdown() the FSM no longer
// owns an active order, so late responses must not drive it (or start a goal that outlives us).

void TaskManagerNode::send_pick_goal(const SendPickAndPlaceGoalEffect &effect) {
    clear_active_handles();
    PickAndPlace::Goal goal;
    goal.order_id = effect.order.order_id;
    goal.color = effect.order.color;

    rclcpp_action::Client<PickAndPlace>::SendGoalOptions options;
    const auto attempt_id = effect.attempt_id;
    options.goal_response_callback =
        [this, attempt_id](const rclcpp_action::ClientGoalHandle<PickAndPlace>::SharedPtr &handle) {
            if (shutdown_done_) {
                if (handle) {
                    pick_client_->async_cancel_goal(handle);
                }
                return;
            }
            if (!handle) {
                apply_effects(fsm_->on_action_rejected(
                    ActionKind::PickAndPlace, attempt_id, "SO-ARM Goal이 거절되었습니다.",
                    std::chrono::steady_clock::now()));
                return;
            }
            if (canceled_attempt_id_ == attempt_id) {
                pick_client_->async_cancel_goal(handle);
                return;
            }
            pick_handle_ = handle;
            apply_effects(fsm_->on_action_accepted(
                ActionKind::PickAndPlace, attempt_id,
                rclcpp_action::to_string(handle->get_goal_id()),
                std::chrono::steady_clock::now()));
        };
    options.feedback_callback =
        [this, order_id = effect.order.order_id](
            rclcpp_action::ClientGoalHandle<PickAndPlace>::SharedPtr,
            const std::shared_ptr<const PickAndPlace::Feedback> feedback) {
            if (shutdown_done_ || !feedback) {
                return;
            }
            RCLCPP_DEBUG(this->get_logger(), "[%s] PICKING feedback order=%s phase=%s",
                         config_.execution_mode.c_str(), order_id.c_str(), feedback->phase.c_str());
        };
    options.result_callback =
        [this, attempt_id](
            const rclcpp_action::ClientGoalHandle<PickAndPlace>::WrappedResult &wrapped) {
            if (shutdown_done_) {
                return;
            }
            pick_handle_.reset();
            const std::string uuid = rclcpp_action::to_string(wrapped.goal_id);
            const std::string code = wrapped.result ? wrapped.result->error_code : "";
            const std::string msg = wrapped.result ? wrapped.result->message : "";
            const bool placed = wrapped.result ? wrapped.result->block_placed : false;
            const bool clear = wrapped.result ? wrapped.result->arm_clear : false;
            apply_effects(fsm_->on_pick_result(attempt_id, uuid, map_result_code(wrapped.code),
                                               code, msg, placed, clear,
                                               std::chrono::steady_clock::now()));
        };
    pick_client_->async_send_goal(goal, options);
}

void TaskManagerNode::send_transfer_goal(const SendTransferGoalEffect &effect) {
    clear_active_handles();
    Transfer::Goal goal;
    goal.order_id = effect.order.order_id;
    goal.color = effect.order.color;

    rclcpp_action::Client<Transfer>::SendGoalOptions options;
    const auto attempt_id = effect.attempt_id;
    options.goal_response_callback =
        [this, attempt_id](const rclcpp_action::ClientGoalHandle<Transfer>::SharedPtr &handle) {
            if (shutdown_done_) {
                if (handle) {
                    transfer_client_->async_cancel_goal(handle);
                }
                return;
            }
            if (!handle) {
                apply_effects(fsm_->on_action_rejected(
                    ActionKind::Transfer, attempt_id, "컨베이어 Goal이 거절되었습니다.",
                    std::chrono::steady_clock::now()));
                return;
            }
            if (canceled_attempt_id_ == attempt_id) {
                transfer_client_->async_cancel_goal(handle);
                return;
            }
            transfer_handle_ = handle;
            apply_effects(fsm_->on_action_accepted(
                ActionKind::Transfer, attempt_id,
                rclcpp_action::to_string(handle->get_goal_id()),
                std::chrono::steady_clock::now()));
        };
    options.feedback_callback =
        [this, order_id = effect.order.order_id](
            rclcpp_action::ClientGoalHandle<Transfer>::SharedPtr,
            const std::shared_ptr<const Transfer::Feedback> feedback) {
            if (shutdown_done_ || !feedback) {
                return;
            }
            RCLCPP_DEBUG(this->get_logger(), "[%s] TRANSFERRING feedback order=%s phase=%s",
                         config_.execution_mode.c_str(), order_id.c_str(), feedback->phase.c_str());
        };
    options.result_callback =
        [this, attempt_id](
            const rclcpp_action::ClientGoalHandle<Transfer>::WrappedResult &wrapped) {
            if (shutdown_done_) {
                return;
            }
            transfer_handle_.reset();
            const std::string uuid = rclcpp_action::to_string(wrapped.goal_id);
            const std::string code = wrapped.result ? wrapped.result->error_code : "";
            const std::string msg = wrapped.result ? wrapped.result->message : "";
            const bool stopped = wrapped.result ? wrapped.result->conveyor_stopped : false;
            const bool in_zone = wrapped.result ? wrapped.result->block_in_pick_zone : false;
            apply_effects(fsm_->on_transfer_result(attempt_id, uuid, map_result_code(wrapped.code),
                                                   code, msg, stopped, in_zone,
                                                   std::chrono::steady_clock::now()));
        };
    transfer_client_->async_send_goal(goal, options);
}

void TaskManagerNode::send_load_goal(const SendLoadGoalEffect &effect) {
    clear_active_handles();
    Load::Goal goal;
    goal.order_id = effect.order.order_id;
    goal.color = effect.order.color;

    rclcpp_action::Client<Load>::SendGoalOptions options;
    const auto attempt_id = effect.attempt_id;
    options.goal_response_callback =
        [this, attempt_id](const rclcpp_action::ClientGoalHandle<Load>::SharedPtr &handle) {
            if (shutdown_done_) {
                if (handle) {
                    load_client_->async_cancel_goal(handle);
                }
                return;
            }
            if (!handle) {
                apply_effects(fsm_->on_action_rejected(
                    ActionKind::Load, attempt_id, "Dobot Goal이 거절되었습니다.",
                    std::chrono::steady_clock::now()));
                return;
            }
            if (canceled_attempt_id_ == attempt_id) {
                load_client_->async_cancel_goal(handle);
                return;
            }
            load_handle_ = handle;
            apply_effects(fsm_->on_action_accepted(
                ActionKind::Load, attempt_id, rclcpp_action::to_string(handle->get_goal_id()),
                std::chrono::steady_clock::now()));
        };
    options.feedback_callback =
        [this, order_id = effect.order.order_id](
            rclcpp_action::ClientGoalHandle<Load>::SharedPtr,
            const std::shared_ptr<const Load::Feedback> feedback) {
            if (shutdown_done_ || !feedback) {
                return;
            }
            RCLCPP_DEBUG(this->get_logger(), "[%s] LOADING feedback order=%s phase=%s",
                         config_.execution_mode.c_str(), order_id.c_str(), feedback->phase.c_str());
        };
    options.result_callback =
        [this, attempt_id](const rclcpp_action::ClientGoalHandle<Load>::WrappedResult &wrapped) {
            if (shutdown_done_) {
                return;
            }
            load_handle_.reset();
            const std::string uuid = rclcpp_action::to_string(wrapped.goal_id);
            const std::string code = wrapped.result ? wrapped.result->error_code : "";
            const std::string msg = wrapped.result ? wrapped.result->message : "";
            const bool loaded = wrapped.result ? wrapped.result->block_loaded : false;
            const bool clear = wrapped.result ? wrapped.result->arm_clear : false;
            apply_effects(fsm_->on_load_result(attempt_id, uuid, map_result_code(wrapped.code),
                                               code, msg, loaded, clear,
                                               std::chrono::steady_clock::now()));
        };
    load_client_->async_send_goal(goal, options);
}

void TaskManagerNode::send_navigate_goal(const SendNavigateGoalEffect &effect) {
    clear_active_handles();
    NavigateToPose::Goal goal;
    goal.pose.header.frame_id = effect.pose.frame_id;
    goal.pose.header.stamp = this->now();
    goal.pose.pose.position.x = effect.pose.x;
    goal.pose.pose.position.y = effect.pose.y;
    goal.pose.pose.position.z = effect.pose.z;
    goal.pose.pose.orientation.x = effect.pose.qx;
    goal.pose.pose.orientation.y = effect.pose.qy;
    goal.pose.pose.orientation.z = effect.pose.qz;
    goal.pose.pose.orientation.w = effect.pose.qw;
    goal.behavior_tree = "";

    rclcpp_action::Client<NavigateToPose>::SendGoalOptions options;
    const auto kind = effect.kind;
    const auto attempt_id = effect.attempt_id;
    options.goal_response_callback =
        [this, kind, attempt_id](
            const rclcpp_action::ClientGoalHandle<NavigateToPose>::SharedPtr &handle) {
            if (shutdown_done_) {
                if (handle) {
                    nav_client_->async_cancel_goal(handle);
                }
                return;
            }
            if (!handle) {
                apply_effects(fsm_->on_action_rejected(kind, attempt_id,
                                                       "Nav2 Goal이 거절되었습니다.",
                                                       std::chrono::steady_clock::now()));
                return;
            }
            if (canceled_attempt_id_ == attempt_id) {
                nav_client_->async_cancel_goal(handle);
                return;
            }
            nav_handle_ = handle;
            apply_effects(fsm_->on_action_accepted(
                kind, attempt_id, rclcpp_action::to_string(handle->get_goal_id()),
                std::chrono::steady_clock::now()));
        };
    options.result_callback =
        [this, kind, attempt_id](
            const rclcpp_action::ClientGoalHandle<NavigateToPose>::WrappedResult &wrapped) {
            if (shutdown_done_) {
                return;
            }
            nav_handle_.reset();
            const std::string uuid = rclcpp_action::to_string(wrapped.goal_id);
            const std::string msg = wrapped.code == rclcpp_action::ResultCode::SUCCEEDED
                                        ? ""
                                        : "Nav2 주행 Goal이 실패했습니다.";
            apply_effects(fsm_->on_navigate_result(kind, attempt_id, uuid,
                                                   map_result_code(wrapped.code), msg,
                                                   std::chrono::steady_clock::now()));
        };
    nav_client_->async_send_goal(goal, options);
}

void TaskManagerNode::cancel_goal(const CancelActiveGoalEffect &effect) {
    canceled_attempt_id_ = effect.attempt_id;
    using enum ActionKind;
    switch (effect.kind) {
    case PickAndPlace:
        if (pick_handle_) {
            pick_client_->async_cancel_goal(pick_handle_);
        }
        break;
    case Transfer:
        if (transfer_handle_) {
            transfer_client_->async_cancel_goal(transfer_handle_);
        }
        break;
    case Load:
        if (load_handle_) {
            load_client_->async_cancel_goal(load_handle_);
        }
        break;
    case NavigateDeliver:
    case NavigateReturn:
        if (nav_handle_) {
            nav_client_->async_cancel_goal(nav_handle_);
        }
        break;
    case None:
        break;
    }
}

} // namespace rlp::task_manager
