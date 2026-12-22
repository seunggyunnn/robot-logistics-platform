#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

namespace rlp::task_manager {

struct WsEndpoint {
    std::string host;
    std::string port;
    std::string target;
    bool valid = false;
    std::string error;
};

[[nodiscard]] WsEndpoint parse_ws_url(std::string_view url);

struct WebSocketCallbacks {
    std::function<void()> on_connected;
    std::function<void(const std::string &reason)> on_disconnected;
    std::function<void(const std::string &payload)> on_message;
    std::function<void(const std::string &error)> on_error;
};

/**
 * Asynchronous Boost.Beast WebSocket client with automatic reconnection and jthread RAII shutdown.
 */
class WebSocketClient {
  public:
    WebSocketClient(std::string url, std::int64_t reconnect_interval_ms,
                    WebSocketCallbacks callbacks);
    ~WebSocketClient();

    WebSocketClient(const WebSocketClient &) = delete;
    WebSocketClient &operator=(const WebSocketClient &) = delete;

    [[nodiscard]] bool start();
    void stop();
    void send(std::string payload);
    [[nodiscard]] bool is_connected() const noexcept;

  private:
    struct Impl;

    std::string url_;
    std::int64_t reconnect_interval_ms_;
    WebSocketCallbacks callbacks_;
    std::shared_ptr<Impl> impl_;
};

} // namespace rlp::task_manager
