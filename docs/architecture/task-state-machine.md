# Task Manager 상태 전이 v1 · 검토안

한 실행 흐름에서 한 주문만 갱신한다. 서버가 FIFO와 재고를, Task Manager가 실물 작업과 ROS Goal을 관리한다. [계약 목록](../interfaces/contract-v1.json)과 [예시 프레임](../interfaces/delivery-v1.json)을 함께 본다.

| 현재 상태 | 다음 단계로 넘어가는 조건 | 다음 상태 |
|---|---|---|
| IDLE | 유효한 task.start, 장비 준비 및 미결 작업 없음 | PICKING |
| PICKING | 블록 투입, SO-ARM 이탈 | TRANSFERRING |
| TRANSFERRING | 벨트 정지 뒤 주문 색상과 픽업 영역 확인 | WAIT_DOCK |
| WAIT_DOCK | 최신 유효 표본에서 블록 일치, 정차 및 정렬 확인 | LOADING |
| LOADING | 블록 적재, 두봇 이탈, 정차 상태 유지 확인 | DELIVERING |
| DELIVERING | 해당 배송 Goal의 Nav2 성공 | WAIT_RECEIPT |
| WAIT_RECEIPT | 현재 주문과 키오스크가 일치하는 task.received | RETURNING |
| RETURNING | 적재 지점 복귀 Goal의 Nav2 성공 | COMPLETED |
| COMPLETED | 서버가 같은 주문의 완료를 저장하고 task.release 전송 | IDLE |
| ERROR | 현장 확인, 장비·재고·주문 상태 대조 및 운영자 초기화 | IDLE |

COMPLETED는 서버가 완료 사실을 저장하기 전에 다음 주문이 시작되는 것을 막기 위한 상태다. 복귀 지점 도착이 다음 적재의 정차 확인을 대체하지 않는다.

## 전이 규칙

- Action 콜백은 활성 order_id, 단계, Goal UUID가 모두 일치해야 한다. 취소 중, 이미 종료된 Goal 또는 다른 주문의 콜백은 로그에만 남긴다. 시간 초과와 결과가 경합하면 단일 실행 흐름에서 먼저 확정한 결정을 유지한다.
- 장비 Action은 [성공 조건](../interfaces/ros2.md)을 모두 충족해야 한다. Vision은 같은 표본에서 주문 색상, 검출, 픽업 영역, 정차와 정렬을 판정한다. 벨트 정지 이후의 표본을 사용한다. 적재 후에는 블록이 픽업 영역에 남아 있을 필요가 없다.
- 적재 중 정차 확인을 잃으면 장비 측 정지 절차를 요청하고 상태를 ERROR로 유지한다. 통신이 끊기거나 정지가 확인되지 않으면 후속 동작은 금지한다. 장치의 물리적 정지 기능은 별도로 검증한다.
- 실행 중 실패, 시간 초과, 결과 불명은 ERROR로 전이한다. 신규 주문, 자동 재시도, 자동 복귀를 차단한다. 오류의 현장 해제는 MVP의 운영 절차로 남기며 키오스크 명령으로 제공하지 않는다.
- 잘못된 주문이나 수령 요청은 요청만 거절하고 진행 중인 정상 주문의 상태를 유지한다. 작업 중 서버 연결만 끊긴 경우에는 현재 단계 결과를 저장하고 전이 경계에서 대기한다. 물리 상태 불명은 ERROR로 처리한다.
- WAIT_RECEIPT에서 사용자가 늦더라도 자동 수령이나 복귀를 실행하지 않는다. COMPLETED는 저장 확인을 기다린다. 명령별 제한 시간은 steady_clock 기준으로 측정한다.

## 모의 시험용 시작값

| 대상 | 시험값 |
|---|---|
| Action 수락 응답 | 3초 |
| PICKING / TRANSFERRING / WAIT_DOCK / LOADING | 30초 / 15초 / 20초 / 30초 |
| DELIVERING / RETURNING | 각각 120초 |
| Vision 표본 최대 경과 / 정차 유지 | 500ms / 1초 |

위 값은 가상 시험용이다. 실물에서는 관측 주기, 정차 오차, 장비 동작 시간을 측정한 뒤 정한다. 모의 설정을 실물 기본값으로 사용하지 않는다.
