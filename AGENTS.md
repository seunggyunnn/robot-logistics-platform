# Robot Logistics Platform 공통 작업 지침

이 저장소는 두 명이 함께 개발하는 ROS 2 Humble 물류 시스템이다. 주문 한 건을 끝까지 처리하는 동작과 실물 장비를 반납한 뒤에도 재현할 수 있는 검증을 우선한다. 설명과 테스트 결과는 한국어로, 코드 식별자와 브랜치명은 영어로 작성한다.

## 작업을 시작할 때

1. `git status -sb`와 `git diff --stat`으로 현재 브랜치와 수정 중인 파일을 확인한다. 기존 변경을 보존하고 요청한 범위만 편집한다.
2. 루트 `README.md`와 담당 패키지의 README를 확인한다. 배포 위치는 `docs/architecture/deployment.md`, 협업 방식은 `docs/development/git-workflow.md`를 따른다.
3. 도구 이름으로 담당 영역을 추정하지 않는다. 같은 모듈을 두 에이전트가 동시에 수정할 때는 변경 파일을 먼저 나눈다. 병렬 작업은 별도 브랜치와 worktree에서 진행한다.

## 작업 경계

아래 패키지 이름은 `ros2_ws/src/` 기준이다. 담당 구분은 협업 기본값이며 요청에서 지정한 범위가 우선한다.

| 담당 | 주로 수정하는 위치 |
|---|---|
| 곽은상 · 플랫폼 | `apps/kiosk/`, `apps/server/`, `logistics_task_manager`, `logistics_navigation`, `logistics_bringup`, `logistics_mock`, `logistics_robodk` |
| 팀원 · 장비 | `logistics_so_arm`, `logistics_conveyor`, `logistics_dobot`, `logistics_vision`, `simulation/robodk/stations/`, `simulation/robodk/models/` |
| 공동 검토 | `logistics_interfaces`, `docs/interfaces/`, 장비 간 공유 설정, 시뮬레이션 초기화 스크립트, 빌드 및 배포 구성 |

- RoboDK 연동 코드는 `logistics_robodk`에서 관리한다. 바이너리 장면 파일은 담당자 한 명만 편집한다.
- 공통 규격은 ROS 정의 파일과 `docs/interfaces/`의 합의된 명세를 기준으로 한다. 아직 비어 있으면 필드, 단위, 토픽 이름이나 오류 코드를 임의로 확정하지 않는다. 독립 구현과 로컬 테스트부터 진행한다.
- 규격 변경이 필요하면 변경 전후와 영향을 받는 송수신자, Mock, RoboDK를 함께 적는다. 합의된 변경은 양쪽 구현과 테스트에 반영하고 MR에서 상대방이 검토한다.

## 구현 원칙

- Node.js 서버가 주문, 재고, FIFO 대기열을 소유한다. C++ Task Manager는 한 번에 한 주문의 장비 작업만 조율한다. 키오스크는 주문 요청, 상태 표시, 수령 확인을 담당한다.
- C++20은 `.clang-format`과 RAII를 따른다. FSM의 상태 갱신은 한 실행 흐름에서 처리한다. WebSocket 콜백은 이벤트를 전달하고, ROS 콜백 안에서 작업 완료를 기다리거나 잠금을 잡은 채 외부 I/O를 수행하지 않는다. 시간 제한은 `std::chrono::steady_clock`으로 측정한다.
- Python은 PEP 8과 `.editorconfig`를 따른다. ROS 통신은 노드에, SDK·GPIO 호출은 드라이버에 둔다. 모듈을 import할 때 장치, 카메라, 모델을 열지 않는다. SO-ARM의 카메라와 추론은 각각 `camera.py`, `inference.py`에서 관리한다.
- 실측 좌표, 장치 경로, 보정값, 목적지는 `config/`에서 관리한다. 좌표계와 단위를 기록한다. 예시 좌표로 실물을 구동하지 않는다.
- 기능 추가에 필요한 최소 변경을 한다. 요청 범위 밖의 재설계, 프레임워크 도입, 전역 환경 변경을 피한다. 새 의존성은 필요한 패키지에 선언한다.

## 실물과 시뮬레이션

- 기본 검증은 장치 없는 단위 테스트나 Mock으로 한다. 실행 모드가 불분명하거나 설정이 비어 있으면 실물 명령을 보내지 않는다. 실물 동작은 사용자가 해당 장비와 동작을 명시적으로 요청하고 현장 준비가 확인된 범위에서만 실행한다.
- 같은 작업에 명령을 받는 서버는 하나만 둔다. Mock과 시뮬레이션은 실물과 ROS 도메인 또는 이름 공간을 분리하고 대상 경로를 확인한다. Twin은 실물 상태를 읽어 시각화한다. 녹화 데이터 재생도 실물 명령 경로와 분리한다.
- 터틀봇의 정차가 확인된 뒤에만 적재한다. 적재 완료와 두봇의 작업 영역 이탈이 모두 확인되어야 출발한다. 상태가 누락되거나 오래된 경우 다음 동작을 보류한다.
- 시간 초과, 연결 단절, 취소 요청만으로 실제 정지나 실패를 단정하지 않는다. 결과가 불명확하면 후속 작업과 자동 재전송을 차단하고 현장 상태를 확인한다. 이미 끝난 작업의 응답이나 다른 주문의 결과로 상태를 전이하지 않는다.
- 로그에는 주문과 작업을 식별할 정보, 장비, 단계, 결과, 소요 시간, 오류 원인을 남긴다. 실물 측정과 시뮬레이션 결과를 구분한다.

## 검증과 전달

저장소 루트에서 변경에 맞는 검사를 선택한다. 전체 구조 검사는 전체 빌드 후 실행한다.

```bash
# 플랫폼 변경 시
bash scripts/setup/build.sh logistics_task_manager

# 장비 변경 시 해당 패키지만 선택 가능
bash scripts/setup/build.sh logistics_so_arm logistics_conveyor logistics_dobot logistics_vision

# 공통 규격 변경 시 전체 빌드와 구조 검사
bash scripts/setup/build.sh
bash scripts/run/check.sh
```

- `check.sh`는 패키지 설치와 앱 메타데이터를 검사한다. 동작은 관련 테스트로 별도 확인한다. 앱은 각 `package.json`에 존재하는 스크립트만 사용한다. 문서 변경은 경로와 `git diff --check`를 확인한다.
- `data/`, 빌드 산출물, 모델 가중치, 비밀값, 로컬 DB를 커밋하지 않는다. 실측·장애 기록은 `docs/experiments/`에 남긴다.
- 커밋 요청 시 변경 파일만 지정하고 `type(scope): 요약` 형식을 사용한다. 기능 브랜치에서 `main`으로 MR을 열며, 명시적 요청 없이 원격 푸시, 병합, 시연 태그 생성은 하지 않는다.
- 결과 보고에는 수정 경로, 실행한 검사와 결과, 검증하지 못한 부분 및 다른 담당자에게 필요한 변경을 적는다. 장비를 구동하지 않았다면 실물 동작을 검증했다고 보고하지 않는다.
