#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace rlp::task_manager {

inline constexpr int kProtocolVersion = 1;
inline constexpr std::size_t kMaxWsFrameBytes = 16384;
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

constexpr std::string_view to_string(TaskState state) noexcept {
    switch (state) {
    case TaskState::Idle:
        return "IDLE";
    case TaskState::Picking:
        return "PICKING";
    case TaskState::Transferring:
        return "TRANSFERRING";
    case TaskState::WaitDock:
        return "WAIT_DOCK";
    case TaskState::Loading:
        return "LOADING";
    case TaskState::Delivering:
        return "DELIVERING";
    case TaskState::WaitReceipt:
        return "WAIT_RECEIPT";
    case TaskState::Returning:
        return "RETURNING";
    case TaskState::Completed:
        return "COMPLETED";
    case TaskState::Error:
        return "ERROR";
    }
    return "ERROR";
}

constexpr std::string_view to_string(ActionKind kind) noexcept {
    switch (kind) {
    case ActionKind::None:
        return "NONE";
    case ActionKind::PickAndPlace:
        return "PICK_AND_PLACE";
    case ActionKind::Transfer:
        return "TRANSFER";
    case ActionKind::Load:
        return "LOAD";
    case ActionKind::NavigateDeliver:
        return "NAVIGATE_DELIVER";
    case ActionKind::NavigateReturn:
        return "NAVIGATE_RETURN";
    }
    return "NONE";
}

constexpr bool is_valid_id(std::string_view value) noexcept {
    if (value.empty() || value.size() > 64) {
        return false;
    }
    for (const char ch : value) {
        const bool alpha = (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z');
        const bool digit = (ch >= '0' && ch <= '9');
        if (!alpha && !digit && ch != '_' && ch != '-') {
            return false;
        }
    }
    return true;
}

constexpr bool is_valid_color(std::string_view color) noexcept {
    return color == "RED" || color == "GREEN" || color == "BLUE";
}

constexpr bool is_valid_error_code(std::string_view code) noexcept {
    return code == kErrorInvalidRequest || code == kErrorOutOfStock || code == kErrorBusy ||
           code == kErrorNotReady || code == kErrorOrderMismatch || code == kErrorInvalidState ||
           code == kErrorPickFailed || code == kErrorTransferFailed || code == kErrorDockInvalid ||
           code == kErrorVisionInvalid || code == kErrorLoadFailed || code == kErrorNavFailed ||
           code == kErrorGoalRejected || code == kErrorTimeout || code == kErrorCanceled ||
           code == kErrorResultUnknown || code == kErrorConnectionLost;
}

constexpr bool is_supported_execution_mode(std::string_view mode) noexcept {
    return mode == "REAL" || mode == "MOCK" || mode == "SIM";
}

} // namespace rlp::task_manager
