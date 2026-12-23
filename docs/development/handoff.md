# 로봇 물류 시스템 개발 인수인계

## 2026-12-22 · Codex에서 Antigravity 및 Gemini로 전환

**다음 작업 전에는 먼저 기존 키오스크 변경을 보존한다.** 아래는 사용자 노트북의 확인 시점 기록이다. 새 세션은 [Git 작업 순서](git-workflow.md)에 따라 현황을 다시 확인한다. 다른 브랜치에서 보이는 파일은 다를 수 있다.

### 확인한 Git 상태

| 항목 | 확인 결과 |
|---|---|
| 원본 | `~/workspace/robot-logistics-platform` · [비공개 GitLab](https://lab.ssafy.com/ges020413/robot-logistics-platform) |
| 로컬 main | `97b8e0c` 모노레포와 ROS 2 Humble 골격 |
| 공통 지침 | `2792f44` · 로컬 docs/agent-guidelines와 저장된 origin/docs/agent-guidelines 참조가 일치 |
| 현재 작업 | `feat/kiosk`의 HEAD는 `2792f44`. main보다 공통 지침 커밋 하나 앞서 있음 |
| 미커밋 | apps/kiosk 아래 수정 7개와 신규 6개. 스테이징 없음. 키오스크 패치와 일치하므로 중복 적용 금지 |
| 원격 | 로컬에 origin/main 참조가 보이지 않음. GitLab의 최신 상태, 기본 브랜치와 MR 병합 여부는 미확인 |

**인수 순서**

1. `git status -sb`, `git diff --cached --stat`, `git ls-files --others --exclude-standard`로 기존 변경을 대조한다. 이 기록을 별도 패치로 받은 경우 문서 변경과 키오스크 변경을 분리한다. 기존 작업이 있는 상태에서 main으로 전환하지 않는다.
2. 기존 키오스크 작업을 이어받기로 한 경우 `cd apps/kiosk`에서 `npm test`를 실행한다. 루트로 돌아와 아래 13개 경로와 실제 차이를 검토한다. 이번 인수 시점에 한해 기존 기능을 먼저 독립 커밋으로 보존하고, 새 지침과 이 문서는 문서 커밋으로 분리한다. 이미 커밋한 변경은 반복하지 않는다.
3. 원격 접근이 가능할 때 `git fetch origin` 후 main과 두 브랜치의 차이를 확인한다. 공통 지침이 아직 main에 없다면 지침 MR이 선행하도록 조율한다. 키오스크와 인터페이스는 별도 작업으로 관리한다. 푸시·MR·병합은 요청 범위에서만 진행한다.
4. 인터페이스 v1은 검토안이다. 실제 반영 여부를 확인한 뒤 별도 `feat/interfaces`에서 검토한다. 현재 사용자 작업 폴더에는 `docs/interfaces/.gitkeep`만 있다. 선행 패치를 적용하기 전에는 `git apply --check`를 실행한다. 이 문서의 요약만으로 새 규격을 확정하지 않는다.

키오스크 변경 목록은 아래와 같다. 모든 경로는 `apps/kiosk/` 기준이다.

- 수정 7개 — `README.md`, `package.json`, `src/main.js`, `src/preload.js`, `src/renderer/app.js`, `src/renderer/index.html`, `src/renderer/style.css`
- 신규 6개 — `assets/parcel.png`, `src/catalog.js`, `src/demo.js`, `src/session.js`, `src/transport.js`, `test/kiosk.test.js`

### 목표와 일정

2026-12-23 수요일까지 개발하고 12월 24일 목요일에 발표한다. 두 사람이 실제 장비를 쓸 수 있는 동안 한 건의 주문부터 수령과 복귀까지 연결하고 동작 영상, 보정값, 지도, 로그를 남기는 것이 우선이다. 반납 후 RoboDK로 전체 시뮬레이션과 읽기 전용 디지털 트윈을 보완한다. 라이선스는 사용 가능하나 모델 확보와 이동 로봇 구현은 확인이 필요하다.

- 곽은상은 Electron 키오스크, Node.js 서버와 SQLite, C++20 Task Manager를 담당한다. 팀원은 Python SO-ARM101 노드를 담당하며 캘리브레이션과 데이터 수집을 진행 중이라고 공유했다. 나머지 장비의 실제 진척과 담당 확정 여부는 팀원과 재확인한다. AGENTS.md의 패키지 구분은 협업 기본안이다.
- 물류 흐름은 주문 → SO-ARM101이 지정 물품 투입 → 컨베이어 이송 → 정차와 정렬 확인 → Dobot Magician 적재 및 이탈 → TurtleBot3 Waffle 배송 → 사용자 수령 확인 → 적재 지점 복귀다.
- 키오스크는 주문과 표시만 맡는다. 서버는 주문 ID, 재고 예약과 차감, FIFO, 중복 요청 처리, 상태 저장을 담당한다. Task Manager가 장비별 ROS 2 Action과 Nav2를 한 주문씩 조율한다. 키오스크에서 장비를 직접 제어하지 않는다.

### 단계별 산출물과 남은 범위

| 단계 | 진행 내역 | 남은 일 |
|---|---|---|
| 1. 설계 | 실물 MVP 우선, 역할과 배포 구성 논의 | 장비별 담당, 네트워크와 실제 실행 환경 확인 |
| 2. 저장소 | GitLab 모노레포, ROS 패키지 10개와 앱 2개 골격, 빌드·검사 스크립트 | GitLab main과 접근 권한 확인 |
| 3. 공통 지침 | AGENTS.md와 GEMINI.md 추가. 이번 문서 작업에서 매 작업 Git 절차와 인수인계 규칙 보강 | 팀 브랜치 반영 확인 |
| 4. 통신 | WebSocket, ROS Action·메시지, 상태 전이, 오류 코드, 정상 거래 예제와 검증용 패치 작성 | 규격 검토와 저장소 반영. 서버 및 장비 구현은 별개 |
| 5. 키오스크 | 세로 UI 및 Electron 코드, 모의 데모, 재접속과 미결 주문 기록, 상태 화면 구현 | 기존 변경 커밋, 실기 터치·실서버·장비 연동 검증 |
| 이후 | 앱 서버, Task Manager, 장비 노드, 주행, RoboDK는 확인한 원본에서 골격 수준 | 별도 요청 후 단계별 진행. 팀원 작업은 별도로 확인 |

기존 노트북 산출물 폴더는 `~/Documents/Codex/2026-12-21/new-chat-3/outputs/`다. 이 경로는 Git에 포함되지 않는다. 다른 PC에서는 별도 전달이 필요하다.

- `rlp-interfaces-v1.patch`와 `rlp-interfaces-v1.md`는 규격 검토용이다. 통신 문서 PDF 이름은 `rlp-communication-v1.pdf`다.
- `rlp-kiosk.patch`, `rlp-kiosk.zip`, `rlp-kiosk-demo.html`은 키오스크 전달본이다. 이후 변경은 저장소의 최신 소스를 기준으로 한다.

### 키오스크 확정 사항

- 7인치 480×800 세로 화면. 회원가입 없이 물품 선택에서 시작한다. 공통 회색 소포 이미지, 세로 카드 목록, 선택 강조, 하단 확인 버튼과 상단 장비 상태 진입을 유지한다.
- 물품 A·B·C는 각각 RED·GREEN·BLUE로 한 개씩 주문한다. 목록은 데이터 기반이다. 시안의 8개는 확장 예시다. 창고 → 현재 키오스크만 활성화한다. 다른 키오스크로 보내기와 출발지·도착지 선택은 후속 범위다.
- 주문 생성과 수령 명령을 자동 재전송하지 않는다. 도착한 본인 주문의 WAIT_RECEIPT에서만 수령을 허용한다. 재접속 시 주문 번호가 있으면 조회한다. 결과가 불명확하면 새 주문을 막고 담당자가 서버와 장비를 대조한다.
- SO-ARM101, 컨베이어, Dobot Magician, TurtleBot3의 연결과 작업 상태를 구분한다. v1에는 장비별 연결 정보가 없다. 선택적 로컬 파일 `KIOSK_DEVICE_FILE`은 1초 간격으로 읽고 5초가 지난 표본은 확인 불가로 표시한다. 실물 수집기는 미구현이다. 데모 예시를 실측으로 해석하지 않는다.

### 통신 검토안 요약

- 로컬 경로는 `ws://127.0.0.1:8080/ws/kiosk` 및 `ws://127.0.0.1:8080/ws/task`다. 키오스크는 `KIOSK_A`, 복귀 지점은 `LOADING_STATION`이다.
- 주문 채널은 `order.create`, `order.accepted`, `order.status`, `order.get`, `order.received`, `error`를 사용한다. 서버는 kiosk_id와 request_id 조합으로 중복을 판정한다. 작업 채널은 `task.start`, `task.status`, `task.received`, `task.release`와 오류 응답을 사용한다.
- 서버의 QUEUED 이후 정상 경로는 PICKING → TRANSFERRING → WAIT_DOCK → LOADING → DELIVERING → WAIT_RECEIPT → RETURNING → COMPLETED다. 서버의 완료 저장과 해제 확인 후 IDLE로 돌아간다. 오류와 통신 단절 시 임의 복귀나 재출고를 금지한다.

### 환경과 검증 기록

| 위치 | 계획 및 확인 상태 |
|---|---|
| 노트북 1 | 네이티브 Ubuntu, ROS 2 Humble, RTX 4050 Laptop, SO-ARM 및 카메라 |
| 노트북 2 | RoboDK, Bridge와 필요 시 SLAM·Nav2. 기존 지도 사용 또는 SLAM 후 지정 좌표 주행 검토 |
| Pi 5 #1 | Raspberry Pi OS, 7인치 터치, 키오스크와 서버·DB. Task Manager도 배치 희망. ROS 2 Humble 구동 가능 여부를 먼저 검증하고 필요하면 분리 |
| Pi 5 #2 | Raspberry Pi OS, TurtleBot3 Waffle 및 LiDAR |
| Pi 5 #3 | Raspberry Pi OS, 별도 컨베이어와 Dobot Magician, RGB-D 연동 계획 |

- 노트북 개발 환경은 nvm과 Node.js 24를 권장했다. 키오스크 설치 스크립트는 Electron 42.0.0을 지정한다. Node.js 24.24.0으로 원본의 `node apps/kiosk/test/kiosk.test.js`를 재실행해 13개가 통과했다. 기존 작업본에서 v1 정상 예제 대조, 모의 화면 전환, 전체 빌드 및 구조 검사를 통과했다.
- 원본에 Electron 바이너리 파일은 있으나 GUI 실행, 화면 배치, Pi 터치, 배포 성공, 실제 서버 통신, ROS 네트워크, 실물 동작은 확인되지 않았다. 같은 네트워크 사용은 계획이며 별도 공유기는 없다.
- `apps/kiosk`에서 `npm run setup` 후 `npm run demo`로 창 모드, `npm start -- --demo`로 전체 화면 모의 시연을 한다. `npm run dev`와 `npm start`는 실제 로컬 서버 연결 모드다. 노트북에서 Pi로는 node_modules를 제외한 앱만 복사하고 Pi에서 setup을 별도로 진행한다. 배포 대상은 실행 직전 확인하고 사용자 계정과 IP는 공유 문서에 고정하지 않는다.

### 다음 작업 제안

우선 키오스크의 기존 변경을 보존하고 Pi에서 모의 주문 한 건을 확인한다. 병행해서 장비 담당자와 v1을 검토한다. 다음 구현 후보는 Node.js 주문 서버와 SQLite, 모의 Task Manager를 이용한 한 건의 통합 시험이다. 실물 접근 기간에는 팔 이탈, 터틀봇 정차 및 수령 후 복귀 등 현장 검증을 우선한다.

## 이후 작업 기록 양식

날짜와 작업명을 제목으로 새 항목을 아래에 추가한다. 과거 검증 결과는 해당 시점 기록으로 보존한다.

- 브랜치와 기준 커밋, 변경 파일 및 결정 사항
- 실행한 검사와 관찰 결과, 모의·실물 구분
- 미검증 범위, 미결 사항과 다음 행동
- 선행 MR 또는 다른 담당자에게 필요한 사항

## 2026-12-22 · 모의 Task Manager 스크립트 추가

- **브랜치·기준**: `main`(`36ae738`, 기존 `feat/interfaces`, `feat/kiosk`, `feat/server` 병합 완료 상태)에서 `feat/mock-task-manager` 분기.
- **변경 파일**: `apps/server/src/mock-task-manager.js`, `apps/server/package.json`, `apps/server/README.md`, `apps/server/test/mock-task-manager.test.js`, `docs/development/handoff.md`.
- **결정 사항**: 외부 의존성 없이 Node.js 22+ 내장 `globalThis.WebSocket` 기반으로 `/ws/task` v1 상태 전이(`IDLE` → `PICKING`~`WAIT_RECEIPT` → 수령 후 `RETURNING` → `COMPLETED` → `task.release` → `IDLE`) 및 선택적 `KIOSK_DEVICE_FILE` 원자적 갱신을 모의하도록 구현했다.
- **검증 결과 (모의/단위)**: `cd apps/server && npm test` 12/12 통과(기존 8 + 신규 4: CLI 옵션, FIFO 2건 완주, `deviceFile` 갱신, 재연결 상태 동기화), `cd apps/kiosk && npm test` 13/13 통과, `node apps/server/src/mock-task-manager.js --help` 및 `git diff --check` 통과.
- **미검증 범위 및 다음 행동**:
  - **라즈베리파이 배포 완료 (모의 연동)**: `apps/server/src/mock-task-manager.js`를 라즈베리파이 `apps/server/src/`에 배포(`scp`, `sha256sum` 일치, Node.js `v24.24.0` `--help` 정상)하고 실행 중인 주문 서버(`127.0.0.1:8080/ws/task`)에 연결해 `IDLE` 동기화 및 대기 주문 `O-0001` `PICKING` 시작 로그를 확인했다.
  - **미검증 범위**: 키오스크 터치 수령 확인부터 복귀·완료까지 전 과정 실기 확인, 실물 장비 및 ROS 2 동작.
  - **다음 행동**: `feat/mock-task-manager`를 `main`에 병합·원격 반영한 뒤 `logistics_task_manager` 또는 `logistics_mock` 구현으로 넘어간다.

## 2026-12-22 · MVP 기준서 v1.0

- 로컬 main 기준 `591453a`에서 분기한 `docs/mvp-requirements` 문서 작업이다. 원격 동기화와 배포는 수행하지 않았다.
- [요구사항 기준서](../architecture/mvp.md)에 10개 모듈의 ID, 우선순위, 완료 조건, 선행 관계와 검증 방법을 정리했다. README와 AGENTS, GEMINI에서 참조한다.
- ID와 선행 관계, 문서 링크와 패치 적용 가능 여부를 점검했다. 구현 코드와 통신 규격은 변경하지 않았다. 실물 검증은 진행하지 않았다.
- SIM-001 모의 연동과 TM-001~008 실물 제어용 C++ 노드를 구분한다. ARM-001 정책 방식은 담당자 협의가 필요하다. SYS-008 실물 수집 경로와 KSK-008 표시를 함께 점검한다.

## 2026-12-22 · C++ Task Manager 구현 (TM-001 ~ TM-008)

- **브랜치·기준**: `main`(`591453a`)에서 `feat/task-manager` 분기 (`docs/mvp-requirements` `7cb9e21`의 MVP 기준서 대조 후 진행).
- **요구사항 ID**: `TM-001`, `TM-002`, `TM-003`, `TM-004`, `TM-005`, `TM-006`, `TM-007`, `TM-008`.
- **변경 파일**: `ros2_ws/src/logistics_task_manager/` (`CMakeLists.txt`, `package.xml`, `README.md`, `config/task_manager.yaml`, `launch/task_manager.launch.py`, `include/logistics_task_manager/{task_state.hpp,order.hpp,task_fsm.hpp,websocket_client.hpp,task_manager.hpp}`, `src/{task_fsm.cpp,websocket_client.cpp,task_manager.cpp,main.cpp}`, `test/{test_task_fsm.cpp,test_websocket_client.cpp}`), `docs/development/handoff.md`.
- **결정 사항**: Boost.Beast 비동기 WebSocket 클라이언트와 순수 결정론적 `TaskFsm`(단일 주문 FSM, `steady_clock` 수락/단계 제한 시간, `attempt_id`/`goal_uuid` 일치 검사, `VisionStatus` 정차·정렬·신선도 검증, 연결 단절 시 물리 전이 보류 및 동기화)을 ROS 2 노드와 분리해 구현했다. 기본 설정은 `execution_mode: ""` 및 `destinations.*.valid: false`로 두어 실측/모의 좌표 지정 전 실물 명령을 차단한다.
- **검증 결과 (빌드/단위/로컬 루프백)**: `bash scripts/setup/build.sh logistics_task_manager` 성공, `colcon test --packages-select logistics_task_manager`에서 `test_task_fsm` 7/7 통과, `test_websocket_client` 2/2 통과(총 CTest 2건 / GTest 9건 실패 0건), `git diff --check` 통과.
- **C++20 모던 리팩터링 및 재검증**: `std::jthread`/`std::stop_token`, `std::span`, `std::ranges`, `concepts`, `std::visit(Overloaded)`, `using enum`, 지정 초기화, `[[nodiscard]]`, `std::set::contains`, 기본 `operator==` 등 ISO C++20 스타일을 적용했다(`g++ 11.4.0`, Ubuntu 22.04/ROS 2 Humble 호환). 재빌드(`-Wall -Wextra -Wpedantic` 경고 0건) 및 `colcon test` 재실행 결과 `test_task_fsm` 7/7, `test_websocket_client` 2/2(총 11건 0실패) 통과.
- **설계·고도화 가이드 PDF**: `docs/architecture/task-manager-guide.pdf`(v1.1 · 8페이지)에 시스템 구성 다이어그램, FSM 상태 전이도, 정상 주문·예외·안전·재연결 순서도, 파일·`FsmEffect`·파라미터 설명, 추후 고도화 포인트 및 코드 검수 수정 내역을 정리하고 전 페이지 이미지 검수를 완료했다.
- **코드 검수 결함 수정 및 재검증**: `std::stop_source` 단일화(Data Race 제거), `async_write` 완료 후 `async_close` 직렬화(`closing_`), `begin_returning` 인자 전달, Action 콜백 `shutdown_done_` 가드·POSIX `sigaction`, `std::chrono::milliseconds`/`nanoseconds` 타입화 및 `read_duration_ms()` 클램핑, `terminated_orders_` 1024건 상한, 투명 조회 `std::less<>`·무할당 키 검사·`package.xml` 의존성(`nlohmann-json-dev`, `boost`, `launch`, `launch_ros`) 및 엄격 경고(`-Wshadow -Wnon-virtual-dtor -Wconversion -Wsign-conversion`)·전 파일 100컬럼 준수를 반영했다. 재빌드(경고 0건) 및 `colcon test` 결과 `test_task_fsm` 9/9, `test_websocket_client` 4/4(총 CTest 2 + GTest 13 = 15건 0실패) 통과.
- **미검증 범위 및 다음 행동**: `logistics_mock`·주문 서버와의 ROS 2 E2E 연동, Nav2 실주행, 실물 장비 연동은 미실행 상태다. 다음 단계로 `logistics_mock` 구현 및 서버↔Task Manager↔Mock E2E 연동 시험을 제안한다.

## 2026-12-22 · 모의 장비(logistics_mock) 구현 및 풀스택 E2E 검증

- **브랜치·기준**: `feat/task-manager`(`56b45f3`)에서 `feat/mock` 분기 (병합 순서: `docs/mvp-requirements` 또는 `feat/task-manager` → `feat/mock` → `main`).
- **요구사항 ID**: `SIM-001`, `SYS-001`, `SYS-003`, `SYS-004`, `SYS-005`, `TM-001 ~ TM-008` (모의 E2E).
- **변경 파일**: `ros2_ws/src/logistics_mock/` (`package.xml`, `setup.py`, `README.md`, `logistics_mock/{simulator.py,node.py}`, `config/{mock_equipment.yaml,mock_task_manager.yaml}`, `launch/mock_system.launch.py`, `test/test_simulator.py`), `tests/integration/e2e_mock_pipeline.test.js`, `docs/development/handoff.md`.
- **결정 사항**: 순수 상태 머신 `MockSimulator`와 `MultiThreadedExecutor` 기반 `MockEquipmentNode`를 분리하고 Action Server 4종(`/logistics/so_arm/pick_and_place`, `/logistics/conveyor/transfer`, `/logistics/dobot/load`, `/navigate_to_pose`)과 `/logistics/vision/status` 퍼블리셔 및 장애 시나리오 6종(`normal`, `pick_arm_not_clear`, `dock_loss_during_load`, `pick_reject`, `vision_wrong_color`, `pick_timeout`)을 구현했다.
- **검증 결과 (빌드/단위/풀스택 모의 E2E)**:
  - `bash scripts/setup/build.sh logistics_mock` 성공.
  - `PYTHONNOUSERSITE=1 PYTHONPATH=ros2_ws/src/logistics_mock python3 -m pytest -v ros2_ws/src/logistics_mock/test/test_simulator.py`: 3/3 통과.
  - `ROS_DOMAIN_ID=87 node --test tests/integration/e2e_mock_pipeline.test.js`: 실제 Node.js 주문 서버 + C++20 `task_manager` + Python `mock_equipment` 3건 모두 통과 (`normal` 2건 FIFO 완주·SQLite 재고 차감, `dock_loss_during_load` Load 취소+`DOCK_INVALID`+후속 차단, `pick_arm_not_clear` `RESULT_UNKNOWN` 차단).
- **미검증 범위 및 다음 행동**: 실물 장비(SO-ARM101, 컨베이어, Dobot, TurtleBot3/Nav2, RGB-D), 라즈베리파이 7인치 터치 실기 연동, 현장 실측값(`config/`) 확정은 미완료 상태다. 다음 단계로 로컬 브랜치 정리·`main` 병합 또는 팀원과 실물 장비 인터페이스·담당 확인을 진행한다.

## 2026-12-23 · RoboDK SO-ARM101 Follower 모델 구축 (SIM-002 일부)

- **브랜치·기준**: GitLab main과 로컬 main이 일치하는 `82ca776`에서 `feat/robodk-simulation` 분기. SO-ARM101 실물 ACT 코드는 기존 브랜치에서 별도 진행한다.
- **요구사항 ID**: `SIM-002` (가상 SO-ARM 모델 준비), `SYS-003` (시뮬레이션 모드 확인). 전체 물류 공정은 아직 미완료다.
- **변경 파일**: `simulation/robodk/models/so_arm/`에 TheRobotStudio 공식 SO-101 Follower URDF, 참조 STL 13개, Apache 2.0 라이선스 보존. `simulation/robodk/scripts/so101_model.py`, `simulation/robodk/stations/so101_follower.rdk`, `simulation/robodk/README.md`, `docs/experiments/so101-robodk-preview.png`.
- **결정 사항**: 원본 소스 커밋 `141aea7bcac2744d92998e30268c413202a56f96`의 기본 `so101_new_calib.urdf`를 사용한다. URDF의 미터를 mm로, 관절 입력 각도를 degree에서 radian으로 변환한다. 5개 팔 관절 및 1개 그리퍼 관절을 RoboDK 부모-자식 프레임과 3D 객체로 구성하고 Python API에서 제어한다. 그리퍼의 LeRobot 정규화 값 대응 및 실물 보정은 추후 확인한다.
- **검증 결과 (SIM)**: Ubuntu 22.04.5 / RoboDK API에서 보고한 6.2.6 / Python 3.10.12 환경. 장면 저장·재개방 성공, 8개 링크 프레임 및 17개 시각 객체 확인. 6개 관절별 20° 회전에서 URDF 대비 자세 일치, 범위 밖 그리퍼 명령 거절 및 모든 기존 관절 자세 보존, 관절 동작 데모 성공. 최종 스크립트로 임시 장면 재생성 후 동일 검사 재통과. Python 구문 검사와 URDF 참조 파일 존재 검사 통과. 시각 증거는 [RoboDK 캡처](../experiments/so101-robodk-preview.png)에 남겼다.
- **미검증 범위 및 다음 행동**: 충돌·동역학, 네이티브 Robot 항목의 MoveJ·역기구학, 물품 집기·컨베이어 투입 및 팔 이탈, ROS 2 연동, 실물 장비 동작은 미검증이다. SIM-002의 다음 단계로 컨베이어, 물품, Dobot 모델 및 공정 배치를 협의하여 구현한다. 공통 규격 및 타 담당 ROS 패키지 변경 없음.

## 2026-12-23 · SO-ARM101 색상 블록 Pick and Place 작업 셀 (SIM-002 일부)

- **브랜치·기준**: 기존 `feat/robodk-simulation`의 `396a79c`에서 연속 개발했다. 기존 SO101 Follower 장면은 유지했다.
- **요구사항 ID**: `SIM-002`의 SO-ARM 투입 단계, `SYS-003`의 실행 모드 확인. 장비 모듈과 공통 통신 계약은 변경하지 않았다.
- **변경 파일**: `simulation/robodk/config/pick_place.json`, `simulation/robodk/scripts/so101_pick_place.py`, `simulation/robodk/stations/so101_pick_place.rdk`, `simulation/robodk/README.md`, `docs/experiments/so101-pick-place-{initial,green-grasp,red-completed}.png`.
- **결정 사항**: 기존 URDF 모델에 24 mm 색상 블록 3개, 적재함 및 120×300 mm 정지 벨트를 배치했다. 가상 mm/degree 설정과 URDF 순기구학에서 각 색상의 집기 및 컨베이어 투입 자세를 산출한다. 지정 블록과 TCP 자세를 대조한 뒤 부모 프레임 부착, 운반, 해제 및 팔 복귀를 수행한다. 벨트 점유 시 다음 집기를 차단한다.
- **검증 결과 (SIM)**: RoboDK 6.2.6에서 작업 셀 파일 생성·저장·재개방 후 RED·GREEN·BLUE 각 1회 집기, 50 mm 상승, 운반, 투입 및 지정 초기 자세 복귀 검사 모두 통과. 선택하지 않은 두 블록의 위치 및 부모 프레임 유지, 부착·해제 순간 위치 불변, 벨트 점유 차단 검사 3회 통과. 팔 형상 AABB와 벨트의 Y축 이격 최소 22.97 mm(가상 기준 5 mm). RED와 GREEN 애니메이션 재실행 성공. 미지원 색상 YELLOW 실행 전 거절, Python 구문, JSON 파싱 검사 통과. 증거는 [초기 배치](../experiments/so101-pick-place-initial.png), [GREEN 집기](../experiments/so101-pick-place-green-grasp.png), [RED 완료](../experiments/so101-pick-place-red-completed.png).
- **미검증 범위 및 다음 행동**: 실제 그립 접촉·힘, 이동 경로 전체 충돌, 벨트 이송·정지, Dobot 적재, ROS 2 연동 및 실물은 미검증이다. SIM-002의 다음 단계는 컨베이어 이송 및 Dobot 픽업 영역 연동이다.

## 2026-12-23 · 컨베이어 이송 및 Dobot의 Waffle 적재 연동 (SIM-002)

- **브랜치·기준**: `feat/robodk-simulation`의 `3e2ad55`에서 연속 개발. 기존 SO101 Follower 및 Pick and Place 장면은 유지했다.
- **요구사항 ID**: `SIM-002` 가상 전체 적재 공정, `SYS-003` 시뮬레이션 모드. ROS 장비 코드 및 공통 규격 변경 없음.
- **변경 파일**: `simulation/robodk/config/loading_cell.json`, `simulation/robodk/scripts/{loading_cell.py,so101_pick_place.py}`, `simulation/robodk/stations/logistics_loading_cell.rdk`, `simulation/robodk/models/turtlebot/`의 Waffle URDF·4개 STL·라이선스, `simulation/robodk/README.md`, `docs/experiments/robodk-loading-*.png`.
- **결정 사항**: RoboDK 공식 Dobot Magician 4축 모델과 ROBOTIS Waffle 형상(원본 커밋 `90a68bd2e3c61c12966779da89d8eeaec82730e9`) 사용. 가상 190 mm 벨트 이송, 32 mm 흡착 도구, 고정 도킹 및 적재함 구성. Dobot의 직선 운반 중 도달 불가 자세를 발견하여 높은 회전 경로로 변경했고 네이티브 역기구학과 관절 한계로 모든 경유점을 확인했다. 실측 좌표는 적용하지 않았다.
- **검증 결과 (SIM)**: RoboDK 6.2.6에서 통합 작업 셀 생성·저장·재개방 성공, RED·GREEN·BLUE 각 1건의 SO-ARM 투입→벨트 이송·정지→Dobot 부착·운반·해제→팔 복귀 통과. 세 색상 모의 벨트 이동 중 적재 차단 및 터틀봇 10 mm 정렬 이탈 차단 검사 통과. 비대상 두 블록 위치 유지, 적재 후 벨트 표지 위치 유지, 적재함 블록 자세 유지, SO-ARM 형상과 벨트 Y축 이격 22.97 mm, Dobot TCP와 적재점 수평 이격 179.5 mm 확인. RED 전체 애니메이션 재실행 통과. [초기 장면](../experiments/robodk-loading-initial.png), [컨베이어 도착](../experiments/robodk-loading-conveyor.png), [Dobot 운반](../experiments/robodk-loading-dobot-carry.png), [적재 완료](../experiments/robodk-loading-complete.png).
- **미검증 범위 및 다음 행동**: SIM-002 완료 조건의 가상 공정 순서를 재현했다. Dobot TCP 이격은 팔 전체 충돌 검증과 구분한다. 실제 장비 접촉력·센서·정렬 및 ROS 통신 검증은 미실행. 다음 단계는 SIM-003의 가상 터틀봇 배송·수령 대기·복귀다.

## 2026-12-23 · TurtleBot3 가상 배송, 수령 대기 및 복귀 (SIM-003)

- **브랜치·기준**: `feat/robodk-simulation`의 `922e421`에서 연속 개발. 기존 적재 셀 및 이전 장면 파일 유지.
- **요구사항 ID**: `SIM-003` (가상 배송·수령·복귀), `SYS-003`, `SYS-005` (SIM 주문 추적). NAV 및 실제 장비 패키지와 공통 규격 변경 없음.
- **변경 파일**: `simulation/robodk/config/delivery_cell.json`, `simulation/robodk/scripts/delivery_cell.py`, `simulation/robodk/stations/logistics_delivery_cell.rdk`, `simulation/robodk/README.md`, `docs/experiments/robodk-delivery-*.png`, `docs/experiments/robodk-delivery-green-history.json`.
- **결정 사항**: 가상 키오스크 A와 수령함, 고정 경로를 배치. 적재 지점 (-100, -705, -90°)과 배송점 (620, -1500, -90°) 사이 편도 1,515 mm 경로를 직진·제자리 회전 및 역방향 주행으로 모사한다. Waffle과 좌우 바퀴, 적재 블록의 위치를 연동하며 가상 점유 영역 이탈을 막는다. 한 장면의 주문 및 상태를 역직렬화 가능한 JSON 파라미터로 저장해 별도 배송·수령 명령 사이에 WAIT_RECEIPT를 유지한다. 주문 ID 일치 전 수령·복귀를 차단하며 CLI 잠금으로 동시 변경을 막는다.
- **검증 결과 (SIM)**: RoboDK 6.2.6에서 배송 셀 생성, 저장·재개방 후 RED 및 BLUE 독립 배송·복귀 성공. 왕복 각 57개 경로 표본 검사, 바퀴 회전 및 복귀 자세 원상 복원, 적재 블록 유지. 도착 전 수령, 타 주문 수령, 중복 수령·배정, 동시 CLI 실행 거절 통과. 가상 장비·키오스크 구역 침범 및 바닥 이탈 경로 거절, Python 구문 및 JSON 검사 통과. GREEN의 별도 `dispatch` 및 `receive` 애니메이션도 성공하고 잘못된 수령 요청 전후 상태 JSON 일치 확인. 증거는 [초기 배치](../experiments/robodk-delivery-initial.png), [수령 대기](../experiments/robodk-delivery-wait.png), [복귀 완료](../experiments/robodk-delivery-complete.png), [GREEN 주문 위치·상태 이력](../experiments/robodk-delivery-green-history.json).
- **미검증 범위 및 다음 행동**: SIM-003의 완료 조건을 가상 장면에서 충족했다. 실제 Nav2, 지도, LiDAR, 동역학 및 전체 충돌·실물 시험은 미실행이다. 다음 단계는 SIM-004의 공통 ROS 2 Action과 기존 Task Manager·주문 서버를 연동한 전체 주문 검증이다.

## 2026-12-23 · 현장 사진 기준 가상 장비 배치 조정 (SIM-002, SIM-003)

- **브랜치·기준**: `feat/robodk-simulation`의 `b75e403`에서 연속 개발. 기존 ACT 및 ROS 패키지·공통 규격 변경 없음.
- **요구사항 ID**: `SIM-002`, `SIM-003`의 가상 물류 공정 및 주행 재검증, `SYS-003` 가상 실행 모드.
- **변경 파일**: `simulation/robodk/config/{loading_cell,delivery_cell}.json`, `simulation/robodk/scripts/{loading_cell,delivery_cell}.py`, `simulation/robodk/stations/logistics_{loading,delivery}_cell.rdk`, `simulation/robodk/README.md`, `docs/experiments/robodk-photo-layout-{loading,delivery}.png`.
- **결정 사항**: 사용자 제공 이미지 6장의 상대 위치를 참고해 상부 사진 오른쪽을 전역 -X, 위쪽을 -Y로 설정했다. 기존 SO-ARM 원점과 그리퍼 경로, 물품 위치, 컨베이어 투입점은 활용하고 Dobot을 (124, -540, 135°), Waffle을 (-245, -540, 180°)로 배치했다. 가상 mm/degree 추정값이며, 도킹 위치 변경에 따라 장비 금지 영역을 직사각형으로 지정하고 편도 2,635 mm 주행 경로를 구성했다. 원본 사진은 기존 사용자 파일로 보존했다.
- **검증 결과 (SIM)**: RoboDK 6.2.6에서 새 적재·배송 셀을 생성하고 RED·GREEN·BLUE 각각의 적재 및 전체 배송·수령·복귀 검증 통과. 이동 벨트·도킹 불일치 적재, 도착 전 또는 다른 주문의 수령·중복 명령 거절 통과. SO-ARM 이격 22.97 mm, Dobot 복귀 TCP 수평 이격 161.6 mm, 왕복 각 96개 표본 가상 점유 영역 검사, 장비·키오스크 침범·바닥 이탈 거절 통과. 장면 저장·재개방 후 초기 자세, 도킹, Dobot 역기구학, 가상 배송 상태·경로 확인. [적재 배치](../experiments/robodk-photo-layout-loading.png), [전체 배치](../experiments/robodk-photo-layout-delivery.png).
- **미검증 범위 및 다음 행동**: 실측 치수와 좌표 보정, 전체 형상 충돌 및 물리 동역학, ROS 2·Nav2 및 실물 검증은 미실행. SIM-004 상위 명령 연동은 후속 단계다.
