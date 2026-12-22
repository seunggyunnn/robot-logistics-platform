# Node.js 주문 서버

주문, 색상별 재고 예약·차감, FIFO 대기열, 멱등성 처리 및 SQLite 영속화를 담당한다.
[WebSocket v1 규격](../../docs/interfaces/websocket.md)과 [오류 코드](../../docs/interfaces/error-codes.md)를 구현하며, 장비 제어는 ROS 2 Task Manager가 맡는다.

## 설치 및 실행

Node.js 22 이상(`node:sqlite` 내장, 권장 Node.js 24)과 npm 환경에서 실행한다.

```bash
cd apps/server
npm install
npm test
npm start
```

- `npm test`는 임시 SQLite DB와 로컬 루프백 WebSocket(`/ws/kiosk`, `/ws/task`)만 사용하며 실물 장비를 구동하지 않는다.
- 실제 Task Manager나 키오스크가 없으면 주문은 `QUEUED` 상태까지만 저장된다.

## 환경 변수

| 변수 | 기본값 | 설명 |
|---|---|---|
| `HOST` | `127.0.0.1` | HTTP/WebSocket 바인딩 주소 |
| `PORT` | `8080` | 리슨 포트 |
| `DB_PATH` | `../../data/db/logistics.db` | SQLite 파일 경로 (저장소 루트 `data/db/logistics.db`) |
| `KIOSK_IDS` | `KIOSK_A` | 허용할 키오스크 ID 목록(쉼표 구분) |
| `INITIAL_STOCK_RED` | `3` | DB 최초 초기화 시 빨간 블록 재고 |
| `INITIAL_STOCK_GREEN` | `3` | DB 최초 초기화 시 초록 블록 재고 |
| `INITIAL_STOCK_BLUE` | `3` | DB 최초 초기화 시 파란 블록 재고 |

## 통신 경로

- 키오스크 채널: `ws://127.0.0.1:8080/ws/kiosk` (`order.create`, `order.received`, `order.get` 수신)
- Task Manager 채널: `ws://127.0.0.1:8080/ws/task` (단일 활성 연결, `task.status`, `error` 수신)
- `PICKING` 성공 후 `TRANSFERRING`(`seq >= 2`) 전이 시 예약 재고를 1회만 실차감하며, `ERROR` 시 예약을 임의로 해제하거나 다음 주문을 자동 시작하지 않는다.
