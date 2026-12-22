#include "logistics_task_manager/websocket_client.hpp"

#include <chrono>
#include <deque>
#include <memory>
#include <utility>

#include <boost/asio/connect.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/post.hpp>
#include <boost/asio/steady_timer.hpp>
#include <boost/beast/core.hpp>
#include <boost/beast/websocket.hpp>

#include "logistics_task_manager/task_state.hpp"

namespace rlp::task_manager {
namespace asio = boost::asio;
namespace beast = boost::beast;
namespace websocket = beast::websocket;
using tcp = asio::ip::tcp;

WsEndpoint parse_ws_url(const std::string &url) {
    WsEndpoint result;
    constexpr std::string_view kPrefix = "ws://";
    if (url.rfind(kPrefix, 0) != 0) {
        result.error = "ws:// 스킴만 지원합니다.";
        return result;
    }

    const std::string rest = url.substr(kPrefix.size());
    if (rest.empty()) {
        result.error = "호스트가 비어 있습니다.";
        return result;
    }

    const std::size_t slash_pos = rest.find('/');
    const std::string authority =
        slash_pos == std::string::npos ? rest : rest.substr(0, slash_pos);
    result.target = slash_pos == std::string::npos ? "/" : rest.substr(slash_pos);
    if (authority.empty()) {
        result.error = "호스트가 비어 있습니다.";
        return result;
    }

    const std::size_t colon_pos = authority.rfind(':');
    if (colon_pos != std::string::npos) {
        result.host = authority.substr(0, colon_pos);
        result.port = authority.substr(colon_pos + 1);
    } else {
        result.host = authority;
        result.port = "80";
    }

    if (result.host.empty() || result.port.empty()) {
        result.error = "호스트 또는 포트가 올바르지 않습니다.";
        return result;
    }
    for (const char ch : result.port) {
        if (ch < '0' || ch > '9') {
            result.error = "포트 번호가 숫자가 아닙니다.";
            return result;
        }
    }

    result.valid = true;
    return result;
}

struct WebSocketClient::Impl : public std::enable_shared_from_this<Impl> {
    Impl(WsEndpoint endpoint, std::int64_t reconnect_ms, WebSocketCallbacks callbacks)
        : endpoint_(std::move(endpoint)), reconnect_ms_(reconnect_ms),
          callbacks_(std::move(callbacks)), resolver_(ioc_), reconnect_timer_(ioc_),
          shutdown_timer_(ioc_) {}

    void begin() {
        started_.store(true);
        asio::post(ioc_, [self = shared_from_this()] { self->do_resolve(); });
        io_thread_ = std::thread([this] { ioc_.run(); });
    }

    void shutdown() {
        bool expected = false;
        if (!stopped_.compare_exchange_strong(expected, true)) {
            if (io_thread_.joinable()) {
                io_thread_.join();
            }
            return;
        }
        if (!started_.load()) {
            return;
        }
        asio::post(ioc_, [self = shared_from_this()] {
            self->reconnect_timer_.cancel();
            self->resolver_.cancel();
            self->write_queue_.clear();
            self->writing_ = false;
            const bool was_connected = self->connected_.exchange(false);
            if (self->ws_) {
                if (was_connected) {
                    auto ws = self->ws_;
                    ws->async_close(websocket::close_code::normal,
                                    [self, ws](beast::error_code) {
                                        self->shutdown_timer_.cancel();
                                        self->ioc_.stop();
                                    });
                    self->shutdown_timer_.expires_after(std::chrono::milliseconds(200));
                    self->shutdown_timer_.async_wait([self](beast::error_code) {
                        self->ioc_.stop();
                    });
                } else {
                    beast::error_code ec;
                    beast::get_lowest_layer(*self->ws_).close();
                    (void)ec;
                    self->ioc_.stop();
                }
            } else {
                self->ioc_.stop();
            }
        });
        if (io_thread_.joinable()) {
            io_thread_.join();
        }
    }

    void enqueue_send(std::string payload) {
        if (stopped_.load()) {
            return;
        }
        asio::post(ioc_, [self = shared_from_this(), msg = std::move(payload)]() mutable {
            if (self->stopped_.load() || !self->connected_.load() || !self->ws_) {
                return;
            }
            self->write_queue_.push_back(std::move(msg));
            if (!self->writing_) {
                self->do_write();
            }
        });
    }

    bool connected() const noexcept { return connected_.load(); }

  private:
    void do_resolve() {
        if (stopped_.load()) {
            return;
        }
        resolver_.async_resolve(endpoint_.host, endpoint_.port,
                                [self = shared_from_this()](beast::error_code ec,
                                                             tcp::resolver::results_type results) {
                                    self->on_resolve(ec, results);
                                });
    }

    void on_resolve(beast::error_code ec, const tcp::resolver::results_type &results) {
        if (stopped_.load()) {
            return;
        }
        if (ec) {
            notify_error("DNS 확인 실패: " + ec.message());
            schedule_reconnect();
            return;
        }

        ws_ = std::make_shared<websocket::stream<beast::tcp_stream>>(ioc_);
        ws_->read_message_max(kMaxWsFrameBytes);
        beast::get_lowest_layer(*ws_).expires_after(std::chrono::seconds(5));
        beast::get_lowest_layer(*ws_).async_connect(
            results, [self = shared_from_this(), ws = ws_](
                         beast::error_code connect_ec, const tcp::resolver::results_type::endpoint_type &) {
                self->on_connect(connect_ec, ws);
            });
    }

    void on_connect(beast::error_code ec,
                    const std::shared_ptr<websocket::stream<beast::tcp_stream>> &ws) {
        if (stopped_.load() || ws != ws_) {
            return;
        }
        if (ec) {
            notify_error("TCP 연결 실패: " + ec.message());
            schedule_reconnect();
            return;
        }

        beast::get_lowest_layer(*ws).expires_never();
        ws->set_option(websocket::stream_base::timeout::suggested(beast::role_type::client));
        const std::string host_header = endpoint_.host + ":" + endpoint_.port;
        ws->async_handshake(host_header, endpoint_.target,
                            [self = shared_from_this(), ws](beast::error_code hs_ec) {
                                self->on_handshake(hs_ec, ws);
                            });
    }

    void on_handshake(beast::error_code ec,
                      const std::shared_ptr<websocket::stream<beast::tcp_stream>> &ws) {
        if (stopped_.load() || ws != ws_) {
            return;
        }
        if (ec) {
            notify_error("WebSocket 핸드셰이크 실패: " + ec.message());
            schedule_reconnect();
            return;
        }

        connected_.store(true);
        write_queue_.clear();
        writing_ = false;
        if (callbacks_.on_connected) {
            callbacks_.on_connected();
        }
        do_read(ws);
    }

    void do_read(const std::shared_ptr<websocket::stream<beast::tcp_stream>> &ws) {
        if (stopped_.load() || ws != ws_) {
            return;
        }
        ws->async_read(read_buffer_, [self = shared_from_this(), ws](beast::error_code ec,
                                                                     std::size_t bytes) {
            self->on_read(ec, bytes, ws);
        });
    }

    void on_read(beast::error_code ec, std::size_t,
                 const std::shared_ptr<websocket::stream<beast::tcp_stream>> &ws) {
        if (ws != ws_) {
            return;
        }
        if (ec) {
            handle_disconnect(ec.message());
            return;
        }

        const std::string payload = beast::buffers_to_string(read_buffer_.data());
        read_buffer_.consume(read_buffer_.size());
        if (!stopped_.load() && callbacks_.on_message) {
            callbacks_.on_message(payload);
        }
        do_read(ws);
    }

    void do_write() {
        if (stopped_.load() || !connected_.load() || !ws_ || write_queue_.empty()) {
            writing_ = false;
            return;
        }
        writing_ = true;
        auto ws = ws_;
        ws->text(true);
        ws->async_write(asio::buffer(write_queue_.front()),
                        [self = shared_from_this(), ws](beast::error_code ec, std::size_t) {
                            self->on_write(ec, ws);
                        });
    }

    void on_write(beast::error_code ec,
                  const std::shared_ptr<websocket::stream<beast::tcp_stream>> &ws) {
        if (ws != ws_) {
            return;
        }
        if (ec) {
            handle_disconnect("송신 실패: " + ec.message());
            return;
        }
        if (!write_queue_.empty()) {
            write_queue_.pop_front();
        }
        if (!write_queue_.empty() && !stopped_.load() && connected_.load()) {
            do_write();
        } else {
            writing_ = false;
        }
    }

    void handle_disconnect(const std::string &reason) {
        const bool was_connected = connected_.exchange(false);
        writing_ = false;
        write_queue_.clear();
        ws_.reset();
        if (!stopped_.load() && was_connected && callbacks_.on_disconnected) {
            callbacks_.on_disconnected(reason);
        }
        if (!stopped_.load()) {
            schedule_reconnect();
        }
    }

    void schedule_reconnect() {
        if (stopped_.load()) {
            return;
        }
        ws_.reset();
        reconnect_timer_.expires_after(std::chrono::milliseconds(reconnect_ms_));
        reconnect_timer_.async_wait([self = shared_from_this()](beast::error_code ec) {
            if (!ec && !self->stopped_.load()) {
                self->do_resolve();
            }
        });
    }

    void notify_error(const std::string &err) const {
        if (!stopped_.load() && callbacks_.on_error) {
            callbacks_.on_error(err);
        }
    }

    WsEndpoint endpoint_;
    std::int64_t reconnect_ms_;
    WebSocketCallbacks callbacks_;
    asio::io_context ioc_;
    tcp::resolver resolver_;
    asio::steady_timer reconnect_timer_;
    asio::steady_timer shutdown_timer_;
    std::shared_ptr<websocket::stream<beast::tcp_stream>> ws_;
    beast::flat_buffer read_buffer_;
    std::deque<std::string> write_queue_;
    bool writing_ = false;
    std::atomic<bool> started_{false};
    std::atomic<bool> stopped_{false};
    std::atomic<bool> connected_{false};
    std::thread io_thread_;
};

WebSocketClient::WebSocketClient(std::string url, std::int64_t reconnect_interval_ms,
                                 WebSocketCallbacks callbacks)
    : url_(std::move(url)), reconnect_interval_ms_(reconnect_interval_ms),
      callbacks_(std::move(callbacks)) {}

WebSocketClient::~WebSocketClient() { stop(); }

bool WebSocketClient::start() {
    if (impl_) {
        return true;
    }
    const WsEndpoint endpoint = parse_ws_url(url_);
    if (!endpoint.valid) {
        if (callbacks_.on_error) {
            callbacks_.on_error(endpoint.error);
        }
        return false;
    }
    impl_ = std::make_shared<Impl>(endpoint, reconnect_interval_ms_, callbacks_);
    impl_->begin();
    return true;
}

bool WebSocketClient::is_connected() const noexcept {
    return impl_ && impl_->connected();
}

void WebSocketClient::stop() {
    if (impl_) {
        impl_->shutdown();
        impl_.reset();
    }
}

void WebSocketClient::send(std::string payload) {
    if (impl_) {
        impl_->enqueue_send(std::move(payload));
    }
}

} // namespace rlp::task_manager
