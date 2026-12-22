# Robot Logistics Platform

7인치 키오스크에서 주문한 색상 블록을 SO-ARM101, 컨베이어, Dobot Magician이 차례로 옮긴다. TurtleBot3 Waffle은 주문 지점까지 배송하고 수령 확인 후 적재 위치로 돌아간다.

**현재 단계는 [통신 규격 v1 검토](docs/interfaces/README.md)다.** ROS 2 타입과 WebSocket 예시를 먼저 확인한다. 실제 제어 노드, 앱 실행, RoboDK 장면은 후속 단계에서 추가한다. C++ 실행 파일은 빌드 확인 문구를 출력하고 종료한다.

## 처음 시작할 때

Ubuntu 22.04, ROS 2 Humble, 시스템 Python 3.10, colcon, CMake, C++20 컴파일러가 설치된 환경에서 저장소 루트로 이동한다.

```bash
bash scripts/setup/init-data.sh
bash scripts/setup/build.sh
bash scripts/run/check.sh
```

마지막에 `OK: 10 ROS packages and 2 app manifests`가 나오면 이 워크스페이스에서 패키지를 찾을 수 있다. 검사 과정에서 모터를 구동하거나 서버를 시작하지 않는다.

일부 패키지만 빌드할 때는 패키지 이름을 인자로 준다. 위의 전체 검사에는 전체 빌드가 필요하다.

```bash
bash scripts/setup/build.sh logistics_task_manager
bash scripts/setup/build.sh logistics_so_arm logistics_dobot logistics_conveyor logistics_vision
```

## 어디서 작업할까

| 경로 | 담당 범위 |
|---|---|
| [apps/kiosk](apps/kiosk) · [apps/server](apps/server) | Electron 화면, Node.js 주문 서버, SQLite |
| [ros2_ws/src](ros2_ws/src) | 공통 인터페이스, C++ Task Manager, Python 장비 노드, Nav2, RoboDK, Mock, Bringup |
| [simulation/robodk](simulation/robodk) | 장면, 모델, 초기화 스크립트 |
| [config](config) | 장비 설정, 실측 좌표, 지도 |
| [docker](docker) | Raspberry Pi용 공통 이미지와 호스트별 Compose 파일을 추가할 위치 |
| [docs](docs) | 설계, Git 협업, 실험 기록 |
| [tests/integration](tests/integration) | 장치에 접근하지 않는 구조 검사 |
| `data/` | Git에 올리지 않는 데이터. 초기화 스크립트로 생성 |

## 협업

- [배포 계획](docs/architecture/deployment.md)과 [Git 작업 순서](docs/development/git-workflow.md)를 먼저 확인한다.
- 공통 ROS 인터페이스와 WebSocket 메시지는 두 사람이 합의한 뒤 구현한다.
- 패키지의 maintainer와 license는 임시 메타데이터다. 배포 조건과 담당자 확정 후 교체한다.
- 측정값은 [실험 기록](docs/experiments/measurements.md)에, 재현 가능한 문제는 [문제 기록](docs/experiments/known-issues.md)에 남긴다.
- 장비 반납 전 기록 영상, 모델, rosbag을 별도로 백업한다. Git에는 실제 비밀번호나 토큰을 포함하지 않는다.
