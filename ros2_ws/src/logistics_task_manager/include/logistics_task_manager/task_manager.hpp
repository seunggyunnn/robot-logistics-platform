#pragma once

#include <chrono>
#include <deque>
#include <memory>
#include <mutex>
#include <span>
#include <string>

#include <logistics_interfaces/action/load.hpp>
#include <logistics_interfaces/action/pick_and_place.hpp>
#include <logistics_interfaces/action/transfer.hpp>
#include <logistics_interfaces/msg/task_status.hpp>
#include <logistics_interfaces/msg/vision_status.hpp>
#include <nav2_msgs/action/navigate_to_pose.hpp>
#include <rclcpp/rclcpp.hpp>
#include <rclcpp_action/rclcpp_action.hpp>

#include "logistics_task_manager/task_fsm.hpp"
#include "logistics_task_manager/websocket_client.hpp"

namespace rlp::task_manager {

/**
 * ROS 2 Humble node bridging WebSocket v1 /ws/task with equipment Action servers and Nav2.
 */
class TaskManagerNode : public rclcpp::Node {
  public:
    using PickAndPlace = logistics_interfaces::action::PickAndPlace;
    using Transfer = logistics_interfaces::action::Transfer;
    using Load = logistics_interfaces::action::Load;
    using NavigateToPose = nav2_msgs::action::NavigateToPose;
    using TaskStatusMsg = logistics_interfaces::msg::TaskStatus;
    using VisionStatusMsg = logistics_interfaces::msg::VisionStatus;

    explicit TaskManagerNode(const rclcpp::NodeOptions &options = rclcpp::NodeOptions());
    ~TaskManagerNode() override;

    void shutdown();

  private:
    struct WsEvent {
        enum class Kind { Connected, Disconnected, Message, Error };
        Kind kind;
        std::string text;
    };

    [[nodiscard]] TaskManagerConfig load_config();
    [[nodiscard]] std::chrono::milliseconds
    read_duration_ms(const std::string &name, std::chrono::milliseconds default_value,
                     std::chrono::milliseconds min_value, std::chrono::milliseconds max_value);
    [[nodiscard]] bool are_action_servers_ready() const;
    void on_tick();
    void on_vision_msg(const VisionStatusMsg::SharedPtr msg);

    void enqueue_ws_event(WsEvent::Kind kind, std::string text);
    void apply_effects(std::span<const FsmEffect> effects);
    void send_pick_goal(const SendPickAndPlaceGoalEffect &effect);
    void send_transfer_goal(const SendTransferGoalEffect &effect);
    void send_load_goal(const SendLoadGoalEffect &effect);
    void send_navigate_goal(const SendNavigateGoalEffect &effect);
    void cancel_goal(const CancelActiveGoalEffect &effect);
    void clear_active_handles();

    TaskManagerConfig config_;
    std::unique_ptr<TaskFsm> fsm_;
    std::unique_ptr<WebSocketClient> ws_client_;

    std::mutex ws_mutex_;
    std::deque<WsEvent> ws_queue_;

    rclcpp::Publisher<TaskStatusMsg>::SharedPtr task_status_pub_;
    rclcpp::Subscription<VisionStatusMsg>::SharedPtr vision_sub_;
    rclcpp::TimerBase::SharedPtr tick_timer_;

    rclcpp_action::Client<PickAndPlace>::SharedPtr pick_client_;
    rclcpp_action::Client<Transfer>::SharedPtr transfer_client_;
    rclcpp_action::Client<Load>::SharedPtr load_client_;
    rclcpp_action::Client<NavigateToPose>::SharedPtr nav_client_;

    rclcpp_action::ClientGoalHandle<PickAndPlace>::SharedPtr pick_handle_;
    rclcpp_action::ClientGoalHandle<Transfer>::SharedPtr transfer_handle_;
    rclcpp_action::ClientGoalHandle<Load>::SharedPtr load_handle_;
    rclcpp_action::ClientGoalHandle<NavigateToPose>::SharedPtr nav_handle_;

    std::uint64_t canceled_attempt_id_ = 0;
    bool shutdown_done_ = false;
};

} // namespace rlp::task_manager
