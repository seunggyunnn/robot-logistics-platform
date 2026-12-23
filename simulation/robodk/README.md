# RoboDK 시뮬레이션

## SO-ARM101 Follower (SIM-002)

[장면 파일](stations/so101_follower.rdk)은 SO-101 Follower의 8개 링크
프레임과 17개 시각 형상을 포함한다. 원본 URDF의 5개 팔 회전 관절과
그리퍼 회전 관절 1개를 부모-자식 프레임으로 구성했다.
Python에서 URDF 관절 각도를 바꾸면 하위 형상과 그리퍼 기준 프레임이 함께
움직인다. RoboDK의 프레임과 객체를 사용한 순기구학 모델이며, 네이티브
Robot 항목의 MoveJ와 역기구학은 아직 제공하지 않는다.

### 모델 출처

- [TheRobotStudio/SO-ARM100](https://github.com/TheRobotStudio/SO-ARM100/tree/141aea7bcac2744d92998e30268c413202a56f96/Simulation/SO101)
  커밋 `141aea7bcac2744d92998e30268c413202a56f96`.
- [so101_new_calib.urdf](models/so_arm/so101_new_calib.urdf)와
  참조 STL 13개를 보존했다. URDF 한 줄의 끝 공백만 제거했다.
  [원본 Apache 2.0 라이선스](models/so_arm/LICENSE)를 함께 제공한다.
- 영상 카메라 모델과 실물 캘리브레이션은 이 장면에 포함하지 않았다.
  시뮬레이션 기하의 단위 변환은 m → mm, 관절 입력은 degree → radian이다.
  그리퍼 각도와 LeRobot 그리퍼 정규화 값의 대응은 실물 보정 후 확인한다.

### 실행과 관절 제어

Ubuntu에서 RoboDK Desktop을 시작하고 `stations/so101_follower.rdk`를
File → Open으로 연다. RoboDK의 실행 모드가 Simulation이어야 한다.
저장소 루트에서 다음 명령을 사용한다 (RoboDK가 홈 디렉터리에 설치된 경우).

```bash
export PYTHONPATH="$HOME/RoboDK/Python${PYTHONPATH:+:$PYTHONPATH}"
python3 simulation/robodk/scripts/so101_model.py verify
python3 simulation/robodk/scripts/so101_model.py demo
```

직접 관절 목표 각도를 설정할 때는 shoulder_pan, shoulder_lift, elbow_flex,
wrist_flex, wrist_roll, gripper 순서로 6개 값을 입력한다.

```bash
python3 simulation/robodk/scripts/so101_model.py joints 20 -15 15 10 -20 30
python3 simulation/robodk/scripts/so101_model.py joints 0 0 0 0 0 0
```

원본 장면을 다시 생성할 때는 기존 장면을 닫고 새 파일 이름을 지정한다.
스크립트는 기존 파일을 덮어쓰지 않는다.

```bash
python3 simulation/robodk/scripts/so101_model.py build --output /tmp/so101_follower_test.rdk
```

### 검증 범위

RoboDK 6.2.6에서 장면 재개방 후 각 관절에 20°를 개별 적용하여 프레임 및
시각 형상 자세가 URDF 계산과 일치하는지 확인했다. 그리퍼 범위 밖 명령
거절과 동작 데모도 검사했다. [장면 캡처](../../docs/experiments/so101-robodk-preview.png).

물품 집기·배치, 충돌 및 동역학, ROS 2 Action 연동은 후속 작업이다.
실물 보정이나 실제 물품 집기 성능을 검증하지 않았으므로 SIM-002의
전체 공정 완료 및 ARM-001~004의 실물 완료 조건은 아직 충족되지 않았다.
