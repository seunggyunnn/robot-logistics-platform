#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <stop_token>
#include <string>
#include <thread>
#include <vector>

#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/post.hpp>
#include <boost/beast/core.hpp>
#include <boost/beast/websocket.hpp>
#include <gtest/gtest.h>

#include "logistics_task_manager/websocket_client.hpp"

namespace rlp::task_manager {
namespace {

namespace asio = boost::asio;
namespace beast = boost::beast;
namespace websocket = beast::websocket;
using tcp = asio::ip::tcp;
using namespace std::chrono_literals;

class LocalWsEchoServer {
  public:
    explicit LocalWsEchoServer(std::uint16_t port = 0)
        : acceptor_(ioc_), work_guard_(asio::make_work_guard(ioc_)) {
        const tcp::endpoint endpoint(asio::ip::make_address("127.0.0.1"), port);
        acceptor_.open(endpoint.protocol());
        acceptor_.set_option(tcp::acceptor::reuse_address(true));
        acceptor_.bind(endpoint);
        acceptor_.listen();
        port_ = acceptor_.local_endpoint().port();
        do_accept();
        thread_ = std::jthread([this](const std::stop_token &) { ioc_.run(); });
    }

    ~LocalWsEchoServer() { stop(); }

    [[nodiscard]] std::uint16_t port() const noexcept { return port_; }

    void stop() {
        bool expected = false;
        if (!stopped_.compare_exchange_strong(expected, true)) {
            return;
        }
        thread_.request_stop();
        asio::post(ioc_, [this] {
            beast::error_code ec;
            acceptor_.close(ec);
            if (active_ws_) {
                beast::get_lowest_layer(*active_ws_).shutdown(tcp::socket::shutdown_both, ec);
                beast::get_lowest_layer(*active_ws_).close(ec);
                active_ws_.reset();
            }
            work_guard_.reset();
            ioc_.stop();
        });
        if (thread_.joinable()) {
            thread_.join();
        }
    }

  private:
    void do_accept() {
        if (stopped_.load()) {
            return;
        }
        acceptor_.async_accept([this](beast::error_code ec, tcp::socket socket) {
            if (ec || stopped_.load()) {
                return;
            }
            auto ws = std::make_shared<websocket::stream<tcp::socket>>(std::move(socket));
            active_ws_ = ws;
            ws->async_accept([this, ws](beast::error_code accept_ec) {
                if (!accept_ec && !stopped_.load()) {
                    do_read(ws, std::make_shared<beast::flat_buffer>());
                }
            });
            do_accept();
        });
    }

    void do_read(const std::shared_ptr<websocket::stream<tcp::socket>> &ws,
                 const std::shared_ptr<beast::flat_buffer> &buf) {
        if (stopped_.load()) {
            return;
        }
        ws->async_read(*buf, [this, ws, buf](beast::error_code ec, std::size_t) {
            if (ec || stopped_.load()) {
                return;
            }
            const auto text = std::make_shared<std::string>(beast::buffers_to_string(buf->data()));
            buf->consume(buf->size());
            ws->text(true);
            ws->async_write(asio::buffer(*text),
                            [this, ws, buf, text](beast::error_code write_ec, std::size_t) {
                                if (!write_ec && !stopped_.load()) {
                                    do_read(ws, buf);
                                }
                            });
        });
    }

    asio::io_context ioc_;
    tcp::acceptor acceptor_;
    asio::executor_work_guard<asio::io_context::executor_type> work_guard_;
    std::uint16_t port_ = 0;
    std::atomic<bool> stopped_{false};
    std::shared_ptr<websocket::stream<tcp::socket>> active_ws_;
    std::jthread thread_;
};

TEST(WebSocketClientTest, ParsesUrlsCorrectly) {
    const auto ok = parse_ws_url("ws://127.0.0.1:8080/ws/task");
    EXPECT_TRUE(ok.valid);
    EXPECT_EQ(ok.host, "127.0.0.1");
    EXPECT_EQ(ok.port, "8080");
    EXPECT_EQ(ok.target, "/ws/task");

    const auto bad = parse_ws_url("http://127.0.0.1:8080/ws/task");
    EXPECT_FALSE(bad.valid);
}

TEST(WebSocketClientTest, ConnectsSendsReceivesAndReconnects) {
    auto server = std::make_unique<LocalWsEchoServer>(0);
    const std::uint16_t port = server->port();
    const std::string url = "ws://127.0.0.1:" + std::to_string(port) + "/ws/task";

    std::mutex mu;
    std::condition_variable cv;
    int connect_count = 0;
    std::vector<std::string> received;

    WebSocketCallbacks cb{
        .on_connected =
            [&] {
                std::lock_guard<std::mutex> lock(mu);
                connect_count += 1;
                cv.notify_all();
            },
        .on_disconnected = {},
        .on_message =
            [&](const std::string &payload) {
                std::lock_guard<std::mutex> lock(mu);
                received.push_back(payload);
                cv.notify_all();
            },
        .on_error = {},
    };

    WebSocketClient client(url, 80ms, cb);
    ASSERT_TRUE(client.start());

    {
        std::unique_lock<std::mutex> lock(mu);
        ASSERT_TRUE(cv.wait_for(lock, 3s, [&] { return connect_count >= 1; }));
    }

    client.send(R"({"v":1,"type":"task.status","state":"IDLE"})");
    {
        std::unique_lock<std::mutex> lock(mu);
        ASSERT_TRUE(cv.wait_for(lock, 3s, [&] { return !received.empty(); }));
        EXPECT_NE(received[0].find("IDLE"), std::string::npos);
    }

    // Stop server and restart on same port -> client must reconnect automatically.
    server->stop();
    server.reset();
    std::this_thread::sleep_for(50ms);
    server = std::make_unique<LocalWsEchoServer>(port);

    {
        std::unique_lock<std::mutex> lock(mu);
        ASSERT_TRUE(cv.wait_for(lock, 4s, [&] { return connect_count >= 2; }));
    }

    client.send(R"({"v":1,"type":"task.status","state":"PICKING"})");
    {
        std::unique_lock<std::mutex> lock(mu);
        ASSERT_TRUE(cv.wait_for(lock, 3s, [&] { return received.size() >= 2; }));
        EXPECT_NE(received[1].find("PICKING"), std::string::npos);
    }

    client.stop();
    EXPECT_FALSE(client.is_connected());
    server->stop();
}

// Regression for the shutdown ordering: stop() right after a burst of sends must wait for the
// in-flight write before closing, and must not hang or touch freed buffers.
TEST(WebSocketClientTest, StopsCleanlyDuringPendingWrites) {
    LocalWsEchoServer server(0);
    const std::string url = "ws://127.0.0.1:" + std::to_string(server.port()) + "/ws/task";

    std::mutex mu;
    std::condition_variable cv;
    bool connected = false;
    WebSocketCallbacks cb{
        .on_connected =
            [&] {
                std::lock_guard<std::mutex> lock(mu);
                connected = true;
                cv.notify_all();
            },
        .on_disconnected = {},
        .on_message = {},
        .on_error = {},
    };

    for (int round = 0; round < 5; ++round) {
        {
            std::lock_guard<std::mutex> lock(mu);
            connected = false;
        }
        WebSocketClient client(url, 50ms, cb);
        ASSERT_TRUE(client.start());
        {
            std::unique_lock<std::mutex> lock(mu);
            ASSERT_TRUE(cv.wait_for(lock, 3s, [&] { return connected; }));
        }
        for (int i = 0; i < 200; ++i) {
            client.send(std::string(512, 'x'));
        }
        const auto begin = std::chrono::steady_clock::now();
        client.stop();
        EXPECT_LT(std::chrono::steady_clock::now() - begin, 2s);
        EXPECT_FALSE(client.is_connected());
    }
}

// Stopping before the connection is ever established must also return promptly.
TEST(WebSocketClientTest, StopsWhileStillConnecting) {
    // Nothing listens on this port, so the client keeps retrying until stop() is called.
    WebSocketClient client("ws://127.0.0.1:1/ws/task", 20ms, WebSocketCallbacks{});
    ASSERT_TRUE(client.start());
    std::this_thread::sleep_for(60ms);
    const auto begin = std::chrono::steady_clock::now();
    client.stop();
    EXPECT_LT(std::chrono::steady_clock::now() - begin, 2s);
    EXPECT_FALSE(client.is_connected());
}

} // namespace
} // namespace rlp::task_manager
