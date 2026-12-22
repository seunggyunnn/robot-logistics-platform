# logistics_mock

실물 장비 없이 실제 C++ `logistics_task_manager`와 Node.js 주문 서버, 키오스크의 전체 연동을 ROS 2 상에서 검증하는 모의 장비 패키지(`SIM-001`, `SYS-001`, `SYS-003`, `SYS-004`)다.

## 제공 인터페이스

- Action Server: `/logistics/so_arm/pick_and_place`, `/logistics/conveyor/transfer`, `/logistics/dobot/load`, `/navigate_to_pose`
- Topic Publisher: `/logistics/vision/status` (`VisionStatus`, `BestEffort` / `Volatile` / `KeepLast(1)`)
- 지원 시나리오(`scenario` 파라미터): `normal`, `pick_arm_not_clear`, `dock_loss_during_load`, `pick_reject`, `vision_wrong_color`, `pick_timeout`

> 실물 장비와 같은 `ROS_DOMAIN_ID`에서 동시에 실행하지 않는다.

## 실행 및 테스트

```bash
# 빌드
bash scripts/setup/build.sh logistics_mock

# 단위 테스트 (pytest)
PYTHONNOUSERSITE=1 PYTHONPATH=ros2_ws/src/logistics_mock python3 -m pytest -v ros2_ws/src/logistics_mock/test/test_simulator.py

# 모의 장비 + Task Manager 함께 실행 (별도 도메인 권장)
ROS_DOMAIN_ID=87 ros2 launch logistics_mock mock_system.launch.py scenario:=normal

# 서버 ↔ Task Manager ↔ Mock 풀스택 E2E 테스트 (저장소 루트)
ROS_DOMAIN_ID=87 node --test tests/integration/e2e_mock_pipeline.test.js
```
