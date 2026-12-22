#include <chrono>
#include <csignal>
#include <memory>

#include <rclcpp/rclcpp.hpp>

#include "logistics_task_manager/task_manager.hpp"

namespace {
using namespace std::chrono_literals;

volatile std::sig_atomic_t g_shutdown_requested = 0;

void handle_signal(int) { g_shutdown_requested = 1; }
} // namespace

int main(int argc, char **argv) {
    static_assert(__cplusplus >= 202002L);
    rclcpp::init(argc, argv, rclcpp::InitOptions(), rclcpp::SignalHandlerOptions::None);

    std::signal(SIGINT, handle_signal);
    std::signal(SIGTERM, handle_signal);

    auto node = std::make_shared<rlp::task_manager::TaskManagerNode>();
    rclcpp::executors::SingleThreadedExecutor executor;
    executor.add_node(node);

    while (rclcpp::ok() && g_shutdown_requested == 0) {
        executor.spin_once(20ms);
    }

    node->shutdown();
    executor.remove_node(node);
    node.reset();
    rclcpp::shutdown();
    return 0;
}
