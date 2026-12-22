# 물류 시스템 통신 규격 v1 · 4단계 검토안

## 두 사람이 먼저 맞출 것

1. SO-ARM, 컨베이어, 두봇은 각각 하나의 Python Action Server를 구현한다. 세 장비가 받는 요청은 모두 `order_id`와 `color`다. Vision은 인식 결과를 발행한다. [ROS 통신표](ros2.md)에서 이름과 성공 판정을 확인한다.
2. C++ Task Manager는 위 세 Action과 Nav2를 호출한다. 주문과 수령 확인은 Node.js 서버를 거친다. [정상 거래 예제](delivery-v1.json)의 frame을 순서대로 확인한다.
3. 시뮬레이션과 Mock에도 같은 타입을 사용한다. [상태 전이표](../architecture/task-state-machine.md)에서 다음 동작 허용 조건을 확인한다. 실측 좌표와 실물 제한 시간은 아직 결정하지 않았다.

| 문서 | 내용 |
|---|---|
| [contract-v1.json](contract-v1.json) | 이름, 타입, 확인 필드, 상태 순서, 오류 코드 목록 |
| [websocket.md](websocket.md) | WebSocket 경로, JSON 메시지, 중복 및 재접속 처리 |
| [error-codes.md](error-codes.md) | 요청 거절과 작업 오류의 구분 |

## 장비 없이 확인하기

Ubuntu 22.04와 ROS 2 Humble에서 저장소 루트를 기준으로 실행한다.

```bash
bash scripts/setup/build.sh
bash scripts/run/check.sh
bash scripts/run/check-contracts.sh
```

마지막 명령은 ROS 메시지 직렬화, 상태 상수, 성공 확인 필드, 비전 기본값, 정상 예시와 변형한 예시의 순서를 검사한다. 실제 액션 서버, WebSocket 서버, 주행이나 안전 동작까지 검증하는 테스트는 아니다.

## 통합 시 확인할 경계 조건

| 입력 또는 상황 | 기대 동작 |
|---|---|
| 동일한 주문 요청이 두 번 도착 | 한 건만 예약하고 같은 주문 ID 반환 |
| PickAndPlace 성공 응답이지만 arm_clear가 false | 컨베이어 정지 유지, RESULT_UNKNOWN |
| 벨트 정지 전 영상만 남음 | 최신 표본이 올 때까지 적재 보류 |
| 정차 정보가 적재 도중 사라짐 | 정지 절차 요청, 배송 차단 |
| Load 제한 시간 이후 성공 콜백 | 이전 주문을 재개하지 않음 |
| 수령 버튼을 두 번 누름 | 복귀 Goal은 한 번만 발행 |
| COMPLETED 저장 응답 유실 | 동일 주문 완료 재확인, 추가 출고 금지 |
| TM 재기동 후 IDLE과 서버 미결 주문이 충돌 | 자동 재전송 없이 현장 확인 |
