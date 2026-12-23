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

단독 Follower 장면의 물품 집기·배치는 아래의 별도 작업 셀에서 구현한다.

## SO-ARM101 가상 Pick and Place (SIM-002 일부)

[작업 셀 장면](stations/so101_pick_place.rdk)에는 SO-ARM101, 물품 적재함,
RED·GREEN·BLUE의 24 mm 블록 및 120×300 mm 컨베이어가 배치되어 있다.
[가상 설정](config/pick_place.json)에 가상 치수와 색상별 집기 자세를 기록했다.
물품 위치는 URDF 순기구학에서 계산하며 실측 보정값으로 사용하지 않는다.

색상별로 집기 지점의 상부에 접근하고 50 mm 수직 경로를 따라 하강한다.
그리퍼를 닫은 후 해당 블록을 그리퍼 프레임에 부착하고, 들어 올리고 회전하여
컨베이어 투입 지점으로 이동한다. 컨베이어 프레임으로 블록을 해제한 뒤 팔을
초기 자세로 복귀시킨다. RoboDK의 부모 프레임 변경을 사용한 기하학적 부착으로
접촉 힘과 실제 그립 성공을 모사하지 않는다.

### 실행

RoboDK에서 `stations/so101_pick_place.rdk`를 열고 Simulation 모드에서
저장소 루트의 터미널로 실행한다.

```bash
export PYTHONPATH="$HOME/RoboDK/Python${PYTHONPATH:+:$PYTHONPATH}"
python3 simulation/robodk/scripts/so101_pick_place.py run RED
```

`GREEN`, `BLUE`도 선택할 수 있다. 한 번 동작하면 선택 색상만 컨베이어에
남으며, 컨베이어 이송 전에는 다음 집기를 거절한다. 현재 작업 셀에서
처음 상태로 돌아가거나 세 색상을 독립 시험하려면 아래 명령을 사용한다.

```bash
python3 simulation/robodk/scripts/so101_pick_place.py reset
python3 simulation/robodk/scripts/so101_pick_place.py verify
```

`verify`는 매 실행마다 세 물품을 동일한 초기 배치에 두고 선택 색상의
부착·운반·배치·이탈과 나머지 물품의 위치 유지, 벨트 점유 시 재집기 차단을
검사한다. 원본 모델과 설정으로 새 장면을 만들 때는 기존 작업 셀을 닫고
다른 출력 파일을 지정한다.

```bash
python3 simulation/robodk/scripts/so101_pick_place.py build --output /tmp/so101_pick_place_test.rdk
```

### 검증 및 다음 범위

- [작업 전 장면](../../docs/experiments/so101-pick-place-initial.png),
  [GREEN 집기 중 장면](../../docs/experiments/so101-pick-place-green-grasp.png),
  [RED 배치 완료 장면](../../docs/experiments/so101-pick-place-red-completed.png).
- RoboDK 6.2.6에서 저장된 작업 셀 재개방 및 세 색상 검증 통과.
  초기 자세에서 팔 시각 형상 전체의 보수적 AABB와 컨베이어 영역의
  Y축 간격은 22.97 mm이며, 가상 제한값 5 mm 이상을 확인했다.
- 컨베이어 이송, Dobot 적재, 전체 동작 중 충돌 검사, 동역학 및 ROS 2 Action
  연동은 후속 작업이다. 실제 물품 집기 성능과 ARM-001~004의 실물 완료
  조건은 검증하지 않았다.
