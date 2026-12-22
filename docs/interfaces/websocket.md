# WebSocket v1 · 검토안

RPi #1의 Node.js가 두 경로에서 수신한다. 기본 제안은 로컬 키오스크 `ws://127.0.0.1:8080/ws/kiosk`, Task Manager `ws://127.0.0.1:8080/ws/task`다. 외부 접속은 이 MVP의 범위 밖이다. 키오스크 A와 적재 지점은 각각 `KIOSK_A`, `LOADING_STATION`으로 등록한다.

[정상 주문 전체 예제](delivery-v1.json)에서 K는 키오스크, S는 서버, TM은 Task Manager다. **실제 전송 대상은 각 항목의 frame 객체 한 개**다. route와 바깥 배열은 테스트에만 쓴다.

## 필드

UTF-8 JSON 객체 하나를 텍스트 프레임 하나로 보낸다. 모든 메시지에 숫자 `v: 1`과 문자열 `type`이 필요하다. 표의 나머지 필드도 필수다. 방향, 버전, 필드, 자료형, 등록된 목적지 및 색상이 잘못되면 실행 전에 거절한다.

- ID는 공백 없는 1~64자의 ASCII 영숫자, 밑줄, 하이픈 조합이다. IDLE과 오류의 빈값 예외는 아래에 명시한다.
- `request_id`는 키오스크가 요청마다 발급한다. 같은 요청의 재전송에서는 원래 값을 재사용한다. `order_id`는 서버가 생성하고 장비 복귀까지 유지한다.
- `color`는 RED, GREEN, BLUE 중 하나다. 주문당 한 개로 고정한다. 키오스크는 좌표나 수량을 보내지 않는다.
- 아래 표에서 **주문**은 `order_id, kiosk_id, color` 세 필드를 뜻한다. **상태**는 주문 필드와 `seq, state, error_code, message`를 뜻한다. JSON 안에 중첩하지 않는다.

| type | 방향 | v, type 외 필드 | 처리 |
|---|---|---|---|
| order.create | K → S | request_id, kiosk_id, color | 재고 확인 후 FIFO 등록 |
| order.accepted | S → K | request_id, 주문 | 서버가 주문을 저장했음을 확인 |
| task.start | S → TM | 주문 | 유휴 상태에서만 실행 |
| task.status | TM → S | 상태 | 연결 직후 현재 상태, 이후 전이마다 발행 |
| order.status | S → K | 상태 | 해당 키오스크로 저장된 상태 전달 |
| order.received | K → S | request_id, kiosk_id, order_id | 고객의 수령 확인 |
| task.received | S → TM | kiosk_id, order_id | WAIT_RECEIPT에서만 복귀 시작 |
| task.release | S → TM | order_id | COMPLETED 저장 후 작업 슬롯 해제 |
| order.get | K → S | request_id, kiosk_id, order_id | 재접속 후 해당 주문의 order.status 조회 |
| error | S → K 또는 TM → S | request_id, order_id, error_code, message | 거절된 요청에 대한 응답 |

## 상태와 복구

1. 서버는 `(kiosk_id, request_id)`와 원본 요청, 처리 결과를 함께 저장한다. 동일 요청은 기존 결과를 반환한다. 같은 키로 다른 내용을 보내면 INVALID_REQUEST다. 주문과 색상별 재고 예약은 동일 트랜잭션으로 처리한다. 집기 성공이 확인되면 한 번만 차감한다. 실물 결과 불명 시 예약을 임의로 풀지 않는다.
2. 대기 중에는 서버가 `QUEUED`, seq 0을 order.status로 제공할 수 있다. QUEUED는 서버 전용이며 Task Manager 상태에 포함하지 않는다. 주문 수락과 장비 작업 시작은 별개다.
3. task.status의 IDLE은 주문 필드 모두 빈 문자열, seq 0이다. 활성 주문의 seq는 1부터 전이마다 1씩 증가하는 uint32다. 같은 상태 재전송은 같은 번호를 쓴다. 정상 상태는 error_code OK와 빈 message를 쓴다. ERROR는 [오류 코드](error-codes.md)와 설명을 포함한다.
4. TM은 실행 중인 동일 주문의 task.start 재수신 시 상태만 회신한다. 종료한 주문 ID는 다시 시작하지 않는다. 서버는 주문별 최근 seq와 상태를 보관한다. 중복·과거 상태로 재고나 장비를 다시 처리하지 않는다. 같은 seq의 다른 내용, 순번 누락 또는 주문 불일치는 자동 진행을 보류하고 대조한다. 서버와 TM의 연결이 끊기면 현재 동작을 무조건 반복하지 않는다. TM은 현재 단계의 결과를 보관하고 새 물리 단계 시작을 보류한다.
5. 연결 복구 시 TM이 task.status를 먼저 보낸다. 서버는 연결당 한 번만 동기화 확인을 보내며 일반 상태 응답에는 재전송하지 않는다. 동일 주문과 진행 상태가 확인되면 서버는 동일 task.start를 동기화 확인으로 보낼 수 있다. TM은 현재 상태만 회신하고 이미 시작한 Goal을 재발행하지 않는다. 양쪽이 진행 중 주문을 다르게 기억하면 현장 확인까지 정지한다. 특히 서버에 미완료 주문이 있는데 TM이 재시작 후 IDLE을 보냈다면 자동 재시작하지 않는다.
6. 수령 버튼은 본인 주문의 WAIT_RECEIPT에서만 활성화한다. 서버는 수령 사실을 저장하고 task.received를 넘긴다. 성공 응답은 RETURNING 상태다. 중복 수령은 현재 상태만 돌려주고 복귀를 반복하지 않는다. 이미 수령한 주문에서 복귀가 실패해도 추가 배송을 만들지 않는다.
7. TM은 복귀 성공 후 COMPLETED를 보관한다. 서버는 완료와 주문 이력을 저장한 뒤 task.release를 보낸다. 동일한 완료를 다시 받으면 재고 변경 없이 release만 다시 보낸다. TM은 해당 주문의 COMPLETED에서만 해제하고 IDLE로 응답한다. 이미 해제한 주문은 다른 주문을 건드리지 않는다. 서버는 IDLE 확인 이후에만 다음 FIFO 주문을 보낸다.

## 예시

```json
{"v":1,"type":"order.create","request_id":"REQ-001","kiosk_id":"KIOSK_A","color":"RED"}
```

```json
{"v":1,"type":"task.status","order_id":"O-001","kiosk_id":"KIOSK_A","color":"RED","seq":5,"state":"ERROR","error_code":"RESULT_UNKNOWN","message":"적재 후 두봇 팔 이탈 미확인"}
```

error는 거절 알림이다. 연계할 수 없는 request_id 또는 order_id만 빈 문자열로 둔다. 진행 중 작업의 실패는 task.status의 ERROR로 전파한다.

```json
{"v":1,"type":"error","request_id":"REQ-003","order_id":"","error_code":"OUT_OF_STOCK","message":"빨간 블록 재고 부족"}
```
