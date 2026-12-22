#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <ranges>
#include <string_view>

namespace rlp::task_manager {

inline constexpr int kProtocolVersion = 1;
inline constexpr std::size_t kMaxWsFrameBytes = 16384;
inline constexpr std::size_t kMaxTerminatedOrderHistory = 1024;
inline constexpr std::string_view kLoadingStationId = "LOADING_STATION";

inline constexpr std::string_view kErrorOk = "OK";
inline constexpr std::string_view kErrorInvalidRequest = "INVALID_REQUEST";
inline constexpr std::string_view kErrorOutOfStock = "OUT_OF_STOCK";
inline constexpr std::string_view kErrorBusy = "BUSY";
inline constexpr std::string_view kErrorNotReady = "NOT_READY";
inline constexpr std::string_view kErrorOrderMismatch = "ORDER_MISMATCH";
inline constexpr std::string_view kErrorInvalidState = "INVALID_STATE";
inline constexpr std::string_view kErrorPickFailed = "PICK_FAILED";
inline constexpr std::string_view kErrorTransferFailed = "TRANSFER_FAILED";
inline constexpr std::string_view kErrorDockInvalid = "DOCK_INVALID";
inline constexpr std::string_view kErrorVisionInvalid = "VISION_INVALID";
inline constexpr std::string_view kErrorLoadFailed = "LOAD_FAILED";
inline constexpr std::string_view kErrorNavFailed = "NAV_FAILED";
inline constexpr std::string_view kErrorGoalRejected = "GOAL_REJECTED";
inline constexpr std::string_view kErrorTimeout = "TIMEOUT";
inline constexpr std::string_view kErrorCanceled = "CANCELED";
inline constexpr std::string_view kErrorResultUnknown = "RESULT_UNKNOWN";
inline constexpr std::string_view kErrorConnectionLost = "CONNECTION_LOST";

inline constexpr auto kValidColors = std::to_array<std::string_view>({
    "RED",
    "GREEN",
    "BLUE",
});

inline constexpr auto kErrorCodes = std::to_array<std::string_view>({
    kErrorInvalidRequest,
    kErrorOutOfStock,
    kErrorBusy,
    kErrorNotReady,
    kErrorOrderMismatch,
    kErrorInvalidState,
    kErrorPickFailed,
    kErrorTransferFailed,
    kErrorDockInvalid,
    kErrorVisionInvalid,
    kErrorLoadFailed,
    kErrorNavFailed,
    kErrorGoalRejected,
    kErrorTimeout,
    kErrorCanceled,
    kErrorResultUnknown,
    kErrorConnectionLost,
});

inline constexpr auto kSupportedExecutionModes = std::to_array<std::string_view>({
    "REAL",
    "MOCK",
    "SIM",
});

enum class TaskState : std::uint8_t {
    Idle = 0,
    Picking = 1,
    Transferring = 2,
    WaitDock = 3,
    Loading = 4,
    Delivering = 5,
    WaitReceipt = 6,
    Returning = 7,
    Completed = 8,
    Error = 9,
};

enum class ActionKind : std::uint8_t {
    None = 0,
    PickAndPlace = 1,
    Transfer = 2,
    Load = 3,
    NavigateDeliver = 4,
    NavigateReturn = 5,
};

enum class ActionTerminalStatus : std::uint8_t {
    Succeeded = 0,
    Aborted = 1,
    Canceled = 2,
    Unknown = 3,
};

[[nodiscard]] constexpr std::string_view to_string(TaskState state) noexcept {
    using enum TaskState;
    switch (state) {
    case Idle:
        return "IDLE";
    case Picking:
        return "PICKING";
    case Transferring:
        return "TRANSFERRING";
    case WaitDock:
        return "WAIT_DOCK";
    case Loading:
        return "LOADING";
    case Delivering:
        return "DELIVERING";
    case WaitReceipt:
        return "WAIT_RECEIPT";
    case Returning:
        return "RETURNING";
    case Completed:
        return "COMPLETED";
    case Error:
        return "ERROR";
    }
    return "ERROR";
}

[[nodiscard]] constexpr std::string_view to_string(ActionKind kind) noexcept {
    using enum ActionKind;
    switch (kind) {
    case None:
        return "NONE";
    case PickAndPlace:
        return "PICK_AND_PLACE";
    case Transfer:
        return "TRANSFER";
    case Load:
        return "LOAD";
    case NavigateDeliver:
        return "NAVIGATE_DELIVER";
    case NavigateReturn:
        return "NAVIGATE_RETURN";
    }
    return "NONE";
}

[[nodiscard]] constexpr bool is_valid_id(std::string_view value) noexcept {
    if (value.empty() || value.size() > 64) {
        return false;
    }
    return std::ranges::all_of(value, [](const char ch) noexcept {
        const bool alpha = (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z');
        const bool digit = (ch >= '0' && ch <= '9');
        return alpha || digit || ch == '_' || ch == '-';
    });
}

[[nodiscard]] constexpr bool is_valid_color(std::string_view color) noexcept {
    return std::ranges::find(kValidColors, color) != kValidColors.end();
}

[[nodiscard]] constexpr bool is_valid_error_code(std::string_view code) noexcept {
    return std::ranges::find(kErrorCodes, code) != kErrorCodes.end();
}

[[nodiscard]] constexpr bool is_supported_execution_mode(std::string_view mode) noexcept {
    return std::ranges::find(kSupportedExecutionModes, mode) != kSupportedExecutionModes.end();
}

// Compile-time contract checks for the pure helpers shared with docs/interfaces.
static_assert(to_string(TaskState::WaitDock) == "WAIT_DOCK");
static_assert(to_string(ActionKind::NavigateReturn) == "NAVIGATE_RETURN");
static_assert(is_valid_id("O-001") && !is_valid_id("") && !is_valid_id("bad id"));
static_assert(is_valid_color("RED") && !is_valid_color("YELLOW"));
static_assert(is_valid_error_code("RESULT_UNKNOWN") && !is_valid_error_code(kErrorOk));
static_assert(is_supported_execution_mode("MOCK") && !is_supported_execution_mode("TWIN"));

} // namespace rlp::task_manager
