# ROS 2 통신 규격 v1 · 검토안

[이름과 상태 목록](contract-v1.json) · [WebSocket](websocket.md) · [전이 조건](../architecture/task-state-machine.md) · [오류 코드](error-codes.md)

## 장비별 구현 위치

Task Manager가 Action Client다. 아래에서 앞의 세 서버는 장비 담당자가 Python으로 구현한다. 이름은 루트 네임스페이스 기준이다.

| 서버 | Action 이름 | 타입 | 성공 시 참이어야 하는 값 |
|---|---|---|---|
| SO-ARM101 | `/logistics/so_arm/pick_and_place` | [PickAndPlace](../../ros2_ws/src/logistics_interfaces/action/PickAndPlace.action) | `block_placed`, `arm_clear` |
| 컨베이어 | `/logistics/conveyor/transfer` | [Transfer](../../ros2_ws/src/logistics_interfaces/action/Transfer.action) | `conveyor_stopped`, `block_in_pick_zone` |
| Dobot | `/logistics/dobot/load` | [Load](../../ros2_ws/src/logistics_interfaces/action/Load.action) | `block_loaded`, `arm_clear` |
| Nav2 | `/navigate_to_pose` | `nav2_msgs/action/NavigateToPose` | 배송과 복귀 모두 해당 Goal의 최종 상태가 SUCCEEDED |

### 장비 Action 3종

- Goal은 비어 있지 않은 서버 발급 `order_id`와 대문자 `color` 두 필드다. 색상은 RED, GREEN, BLUE만 허용한다. 한 건은 블록 한 개다.
- 각 서버는 동작 중 새 Goal을 거절한다. 같은 주문·단계의 중복 Goal도 재실행하지 않는다. Task Manager가 주문, 현재 단계, ROS Goal UUID를 연계한다. Goal 수락 전에는 전송 시 생성한 시도 식별자로 콜백을 구분한다.
- Feedback의 `phase`는 장비별 표시 문자열이다. 예를 들어 GRASPING, MOVING, RETRACTING을 보낼 수 있다. Feedback만으로 다음 장비를 기동하지 않는다.
- 성공은 ROS 최종 상태 SUCCEEDED, `error_code == "OK"`, 위 표의 두 확인값이 모두 참인 경우다. `message`는 사람이 읽는 설명이다. 성공 여부를 문자열 설명에서 추론하지 않는다. 결과 누락이나 모순은 RESULT_UNKNOWN이다.
- SO-ARM의 이탈은 컨베이어 동작 영역을 벗어났다는 뜻이다. 컨베이어는 해당 Goal 이후 관측된 주문 색상 블록을 정지 후 다시 확인한다. Dobot은 적재 위치에서 팔이 빠져나온 뒤에만 이탈을 보고한다.
- Nav2에는 기존 Humble 타입을 그대로 사용한다. `pose.header.frame_id = "map"`과 등록된 목적지 자세를 쓰며 `behavior_tree`는 기본 설정이면 빈 문자열이다. 사용자 정의 결과 필드를 기대하지 않는다. 도착 결과와 실제 적재 위치 정렬은 별도로 판단한다.

### SO-ARM 구현 예시

아래 코드는 메시지만 만든다. 드라이버나 장비를 시작하지 않는다.

```python
from logistics_interfaces.action import PickAndPlace
from logistics_interfaces.msg import TaskStatus

goal = PickAndPlace.Goal(order_id="O-001", color="RED")
feedback = PickAndPlace.Feedback(phase="GRASPING")
result = PickAndPlace.Result(
    error_code=TaskStatus.PICK_FAILED, message="블록 미검출",
    block_placed=False, arm_clear=False,
)
```

## 상태 토픽

| 이름 | 발행 → 구독 | 양쪽 QoS 제안 |
|---|---|---|
| `/logistics/vision/status` | Vision → 컨베이어, Dobot, Task Manager | Best effort, volatile, Keep last 1 |
| `/logistics/task/status` | Task Manager → 운영 도구, RoboDK, 기록기 | Reliable, transient local, Keep last 1 |

- [VisionStatus](../../ros2_ws/src/logistics_interfaces/msg/VisionStatus.msg)는 관측 시각과 좌표계를 포함한 전체 표본이다. 검출 실패 시에도 false와 빈 색상으로 발행한다. 이전 참값을 유지하지 않는다. `header.stamp`는 촬영 시각이고 `header.frame_id`는 보정된 `workcell`이다.
- `block_position`은 블록 중심, `dock_pose`는 터틀봇 적재 기준점이다. 두 필드 모두 workcell 기준이며 길이는 m, 회전은 정규화한 쿼터니언이다. SDK에서 mm를 요구하면 드라이버 경계에서 변환한다. 위치는 각각 `block_position_valid`, `dock_pose_valid`가 참일 때만 사용한다.
- 고정 픽업 좌표 모드는 현장 보정값이 있고 일치하는 블록과 픽업 영역이 확인될 때만 쓴다. 동적 픽업에는 유효한 블록 위치도 필요하다. 도킹은 유효한 자세, 정렬 범위 충족, 연속 관측으로 확인한 정지 상태를 모두 요구한다. 보정 기준이 없으면 허용하지 않는다.
- 시각 동기화와 좌표계를 확인한다. 역순, 미래, 오래된 표본과 미수신 상태를 거부한다. 촬영 시각의 경과 시간과 마지막 수신 후 단조 시계 경과 시간을 모두 확인한다. 판정 한계와 정차 유지 시간은 실측한 뒤 설정한다. 미설정이면 실물 전이를 금지한다.
- [TaskStatus](../../ros2_ws/src/logistics_interfaces/msg/TaskStatus.msg)는 상태가 바뀔 때 발행한다. `header.stamp`는 전이 시각이고 `frame_id`는 빈 값이다. 나머지 필드는 WebSocket의 task.status와 일치한다. 이 토픽은 표시용이며 과거 상태로 장비를 기동하지 않는다.

## 실물과 가상 장비

| 모드 | 명령 수신자 | 상태의 출처 |
|---|---|---|
| REAL | 실제 장비 서버와 Nav2 | 실측 |
| SIM | RoboDK Bridge가 네 종류의 Action 제공 | 가상 장면, 주행은 목표 자세까지 모사 |
| MOCK | Mock 서버 | 테스트 시나리오 |
| TWIN | 실제 장비 서버와 Nav2 | Bridge는 상태만 구독 |

모드별 명령 경로를 분리하고 같은 이름의 서버는 하나만 실행한다. SIM과 MOCK도 동일 형식의 VisionStatus를 발행한다. TWIN은 작업 단계만으로 실제 관절 위치를 추정하지 않는다. 실제 자세 재현에는 추가로 관절 상태와 TF 등 실측 데이터 연결이 필요하다.
