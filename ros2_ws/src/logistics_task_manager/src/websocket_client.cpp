#include "logistics_task_manager/websocket_client.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <deque>
#include <memory>
#include <ranges>
#include <stop_token>
#include <thread>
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
using namespace std::chrono_literals;

namespace {
constexpr auto kConnectTimeout = 5s;
constexpr auto kCloseGrace = 200ms;
} // namespace

WsEndpoint parse_ws_url(std::string_view url) {
    WsEndpoint result;
    constexpr std::string_view kPrefix = "ws://";
    if (!url.starts_with(kPrefix)) {
        result.error = "ws:// 스킴만 지원합니다.";
        return result;
    }

    const std::string_view rest = url.substr(kPrefix.size());
    if (rest.empty()) {
        result.error = "호스트가 비어 있습니다.";
        return result;
    }

    const std::size_t slash_pos = rest.find('/');
    const std::string_view authority =
        slash_pos == std::string_view::npos ? rest : rest.substr(0, slash_pos);
    result.target = slash_pos == std::string_view::npos ? "/" : std::string(rest.substr(slash_pos));
    if (authority.empty()) {
        result.error = "호스트가 비어 있습니다.";
        return result;
    }

    const std::size_t colon_pos = authority.rfind(':');
    if (colon_pos != std::string_view::npos) {
        result.host = std::string(authority.substr(0, colon_pos));
        result.port = std::string(authority.substr(colon_pos + 1));
    } else {
        result.host = std::string(authority);
        result.port = "80";
    }

    if (result.host.empty() || result.port.empty()) {
        result.error = "호스트 또는 포트가 올바르지 않습니다.";
        return result;
    }
    const auto is_digit = [](const char ch) noexcept { return ch >= '0' && ch <= '9'; };
    if (!std::ranges::all_of(result.port, is_digit)) {
        result.error = "포트 번호가 숫자가 아닙니다.";
        return result;
    }

    result.valid = true;
    return result;
}

/**
 * All socket state is touched only on the io_context thread. The shared surface with other
 * threads is limited to stop_source_ (thread-safe) and the connected_/started_ atomics.
 *
 * Shutdown ordering (Boost.Beast forbids overlapping async_write and async_close):
 *   request_stop -> begin_close() on the io thread -> wait for an in-flight write to finish
 *   -> async_close -> io_context runs out of work -> thread joins.
 * A 200ms grace timer closes the socket if the peer never completes the close handshake.
 */
struct WebSocketClient::Impl : public std::enable_shared_from_this<Impl> {
    using Stream = websocket::stream<beast::tcp_stream>;

    Impl(WsEndpoint endpoint, std::chrono::milliseconds reconnect, WebSocketCallbacks callbacks)
        : endpoint_(std::move(endpoint)), reconnect_(reconnect), callbacks_(std::move(callbacks)),
          resolver_(ioc_), reconnect_timer_(ioc_), shutdown_timer_(ioc_) {}

    ~Impl() { stop_source_.request_stop(); }

    void begin() {
        started_.store(true);
        asio::post(ioc_, [self = shared_from_this()] { self->do_resolve(); });
        io_thread_ = std::jthread([this] { ioc_.run(); });
    }

    void shutdown() {
        const bool first_request = stop_source_.request_stop();
        if (first_request && started_.load()) {
            asio::post(ioc_, [self = shared_from_this()] { self->begin_close(); });
        }
        if (io_thread_.joinable()) {
            io_thread_.join();
        }
    }

    void enqueue_send(std::string payload) {
        if (should_stop()) {
            return;
        }
        asio::post(ioc_, [self = shared_from_this(), msg = std::move(payload)]() mutable {
            if (self->closing_ || self->should_stop() || !self->connected_.load() || !self->ws_) {
                return;
            }
            self->write_queue_.push_back(std::move(msg));
            if (!self->writing_) {
                self->do_write();
            }
        });
    }

    [[nodiscard]] bool connected() const noexcept { return connected_.load(); }

  private:
    [[nodiscard]] bool should_stop() const noexcept { return stop_source_.stop_requested(); }

    void do_resolve() {
        if (should_stop()) {
            return;
        }
        resolver_.async_resolve(
            endpoint_.host, endpoint_.port,
            [self = shared_from_this()](beast::error_code ec, tcp::resolver::results_type results) {
                self->on_resolve(ec, results);
            });
    }

    void on_resolve(beast::error_code ec, const tcp::resolver::results_type &results) {
        if (should_stop()) {
            return;
        }
        if (ec) {
            notify_error("DNS 확인 실패: " + ec.message());
            schedule_reconnect();
            return;
        }

        ws_ = std::make_shared<Stream>(ioc_);
        ws_->read_message_max(kMaxWsFrameBytes);
        beast::get_lowest_layer(*ws_).expires_after(kConnectTimeout);
        beast::get_lowest_layer(*ws_).async_connect(
            results, [self = shared_from_this(), ws = ws_](
                         beast::error_code connect_ec,
                         const tcp::resolver::results_type::endpoint_type &) {
                self->on_connect(connect_ec, ws);
            });
    }

    void on_connect(beast::error_code ec, const std::shared_ptr<Stream> &ws) {
        if (should_stop() || ws != ws_) {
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

    void on_handshake(beast::error_code ec, const std::shared_ptr<Stream> &ws) {
        if (should_stop() || ws != ws_) {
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

    void do_read(const std::shared_ptr<Stream> &ws) {
        if (ws != ws_) {
            return;
        }
        ws->async_read(read_buffer_,
                       [self = shared_from_this(), ws](beast::error_code ec, std::size_t bytes) {
                           self->on_read(ec, bytes, ws);
                       });
    }

    void on_read(beast::error_code ec, std::size_t, const std::shared_ptr<Stream> &ws) {
        if (ws != ws_) {
            return;
        }
        if (ec) {
            handle_disconnect(ec.message());
            return;
        }

        const std::string payload = beast::buffers_to_string(read_buffer_.data());
        read_buffer_.consume(read_buffer_.size());
        if (!should_stop() && callbacks_.on_message) {
            callbacks_.on_message(payload);
        }
        do_read(ws);
    }

    // The payload lives in a shared_ptr captured by the completion handler, so dropping the
    // queue (shutdown, reconnect) can never free a buffer that async_write is still reading.
    void do_write() {
        if (closing_ || should_stop() || !connected_.load() || !ws_ || write_queue_.empty()) {
            writing_ = false;
            return;
        }
        writing_ = true;
        auto payload = std::make_shared<std::string>(std::move(write_queue_.front()));
        write_queue_.pop_front();
        auto ws = ws_;
        ws->text(true);
        ws->async_write(asio::buffer(*payload),
                        [self = shared_from_this(), ws, payload](beast::error_code ec,
                                                                 std::size_t) {
                            self->on_write(ec, ws);
                        });
    }

    void on_write(beast::error_code ec, const std::shared_ptr<Stream> &ws) {
        if (ws != ws_) {
            return;
        }
        writing_ = false;
        if (ec) {
            handle_disconnect("송신 실패: " + ec.message());
            return;
        }
        if (closing_) {
            start_close();
            return;
        }
        if (!write_queue_.empty() && !should_stop() && connected_.load()) {
            do_write();
        }
    }

    void begin_close() {
        closing_ = true;
        reconnect_timer_.cancel();
        resolver_.cancel();
        write_queue_.clear();
        const bool handshaken = connected_.exchange(false);
        if (!ws_) {
            return;
        }
        if (!handshaken) {
            // Still connecting or handshaking: closing the socket aborts those operations.
            beast::get_lowest_layer(*ws_).close();
            return;
        }

        auto ws = ws_;
        shutdown_timer_.expires_after(kCloseGrace);
        shutdown_timer_.async_wait([self = shared_from_this(), ws](beast::error_code ec) {
            if (!ec) {
                beast::get_lowest_layer(*ws).close();
            }
        });
        if (!writing_) {
            start_close();
        }
    }

    void start_close() {
        auto ws = ws_;
        if (!ws) {
            return;
        }
        ws->async_close(websocket::close_code::normal,
                        [self = shared_from_this(), ws](beast::error_code) {
                            self->shutdown_timer_.cancel();
                        });
    }

    void handle_disconnect(const std::string &reason) {
        const bool was_connected = connected_.exchange(false);
        writing_ = false;
        write_queue_.clear();
        ws_.reset();
        if (!should_stop() && was_connected && callbacks_.on_disconnected) {
            callbacks_.on_disconnected(reason);
        }
        if (!should_stop()) {
            schedule_reconnect();
        }
    }

    void schedule_reconnect() {
        if (should_stop()) {
            return;
        }
        ws_.reset();
        reconnect_timer_.expires_after(reconnect_);
        reconnect_timer_.async_wait([self = shared_from_this()](beast::error_code ec) {
            if (!ec && !self->should_stop()) {
                self->do_resolve();
            }
        });
    }

    void notify_error(const std::string &err) const {
        if (!should_stop() && callbacks_.on_error) {
            callbacks_.on_error(err);
        }
    }

    WsEndpoint endpoint_;
    std::chrono::milliseconds reconnect_;
    WebSocketCallbacks callbacks_;
    asio::io_context ioc_;
    tcp::resolver resolver_;
    asio::steady_timer reconnect_timer_;
    asio::steady_timer shutdown_timer_;
    std::shared_ptr<Stream> ws_;
    beast::flat_buffer read_buffer_;
    std::deque<std::string> write_queue_;
    bool writing_ = false;
    bool closing_ = false;
    std::stop_source stop_source_;
    std::atomic<bool> started_{false};
    std::atomic<bool> connected_{false};
    std::jthread io_thread_;
};

WebSocketClient::WebSocketClient(std::string url, std::chrono::milliseconds reconnect_interval,
                                 WebSocketCallbacks callbacks)
    : url_(std::move(url)), reconnect_interval_(reconnect_interval),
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
    impl_ = std::make_shared<Impl>(endpoint, reconnect_interval_, callbacks_);
    impl_->begin();
    return true;
}

bool WebSocketClient::is_connected() const noexcept { return impl_ && impl_->connected(); }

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
