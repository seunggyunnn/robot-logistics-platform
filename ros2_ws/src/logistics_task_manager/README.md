# logistics_task_manager

C++20 기반 ROS 2 Humble 작업 상태 관리자(`TM-001 ~ TM-008`)다.
Node.js 주문 서버의 `/ws/task`(WebSocket v1)와 ROS 2 장비 Action/Nav2·Vision 토픽을 단일 실행 흐름 FSM으로 조율한다.

## 구현 구성

- `task_fsm` ([task_fsm.hpp](include/logistics_task_manager/task_fsm.hpp), [task_fsm.cpp](src/task_fsm.cpp)): 단일 주문 상태 전이(`IDLE` → `PICKING` → `TRANSFERRING` → `WAIT_DOCK` → `LOADING` → `DELIVERING` → `WAIT_RECEIPT` → `RETURNING` → `COMPLETED` → `IDLE`, 오류 시 `ERROR`), `steady_clock` 제한 시간, `attempt_id`/`goal_uuid` 일치 검사, `VisionStatus` 정차·정렬·신선도 검증, 연결 단절 시 물리 전이 보류 및 동기화
- `websocket_client` ([websocket_client.hpp](include/logistics_task_manager/websocket_client.hpp), [websocket_client.cpp](src/websocket_client.cpp)): Boost.Beast 비동기 WebSocket 클라이언트(자동 재연결, RAII 종료)
- `TaskManagerNode` ([task_manager.hpp](include/logistics_task_manager/task_manager.hpp), [task_manager.cpp](src/task_manager.cpp), [main.cpp](src/main.cpp)): `/logistics/so_arm/pick_and_place`, `/logistics/conveyor/transfer`, `/logistics/dobot/load`, `/navigate_to_pose` Action Client와 `/logistics/vision/status` 구독, `/logistics/task/status` 발행

## 빌드 및 테스트

저장소 루트에서 아래 순서로 빌드와 GTest 단위·로컬 WebSocket 테스트를 실행한다.

```bash
bash scripts/setup/build.sh logistics_task_manager
source /opt/ros/humble/setup.bash
source ros2_ws/install/setup.bash
cd ros2_ws
colcon test --packages-select logistics_task_manager --event-handlers console_direct+
colcon test-result --verbose
```

## 실행 참고

기본 [task_manager.yaml](config/task_manager.yaml)은 안전을 위해 `execution_mode: ""`와 `destinations.*.valid: false`로 두어 실측/모의 좌표와 실행 모드가 명시되기 전까지 `task.start`를 `NOT_READY`로 거절한다. 모의 또는 실물 연동 시 유효한 파라미터 파일을 별도로 지정한다.

```bash
ros2 launch logistics_task_manager task_manager.launch.py execution_mode:=MOCK params_file:=/path/to/mock_params.yaml
```
