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
- 컨베이어 이송과 Dobot 적재는 아래 작업 셀에서 연속 구현한다. 전체 동작 중
  충돌 검사, 동역학, ROS 2 Action 연동 및 실물은 이 단계에서 검증하지 않았다.

## 컨베이어 이송과 Dobot 적재 (SIM-002)

[통합 적재 장면](stations/logistics_loading_cell.rdk)에 SO-ARM101, 컨베이어,
Dobot Magician, 정차된 TurtleBot3 Waffle과 적재함이 배치되어 있다.
[가상 설정](config/loading_cell.json)의 장비 위치와 치수는 시뮬레이션 전용이다.

1. SO-ARM101이 요청 색상 블록을 벨트에 투입하고 복귀한다.
2. 벨트와 블록을 190 mm 이송한 뒤 픽업 지점에서 가상 정지 상태를 확인한다.
3. 벨트 정지, 요청 색상의 픽업 위치, 가상 터틀봇 도킹 자세를 확인한다.
4. Dobot의 4개 관절로 역기구학을 계산해 흡착 도구를 블록 윗면에 접근시킨다.
5. 블록을 도구에 부착한 뒤 높이를 확보하고 로봇 중심을 따라 회전 이동한다.
6. Waffle 적재함에 블록을 해제하고 Dobot을 초기 자세로 복귀시킨다.

가상 벨트는 프레임 위치 및 정지 상태로 판정한다. Dobot 적재는 형상의
부착·해제로 모사한다. 모든 Dobot 경유 자세의 역기구학과 관절 한계를
확인하고, 적재 중에도 가상 정차·정렬 조건을 다시 검사한다.

### 모델 출처

- [RoboDK 공식 Dobot Magician](https://robodk.com/robot/Dobot/Magician) 모델을
  사용한다. 원본 `.robot` 파일은 별도로 다운로드하고 완성 장면에 포함했다.
  흡착 도구의 기하는 가상 32 mm 도구로 스크립트에서 생성한다.
- [ROBOTIS turtlebot3](https://github.com/ROBOTIS-GIT/turtlebot3/tree/90a68bd2e3c61c12966779da89d8eeaec82730e9/turtlebot3_description)
  커밋 `90a68bd2e3c61c12966779da89d8eeaec82730e9`에서 Waffle URDF,
  베이스, 좌우 바퀴, LiDAR STL을 가져왔다. [Apache 2.0 라이선스](models/turtlebot/LICENSE)를
  보존했다. 카메라 형상은 가져오지 않았다. 적재함 형상과 위치는 가상 설정이다.

### 실행

RoboDK에서 `stations/logistics_loading_cell.rdk`를 연다.
Simulation 모드에서 저장소 루트 기준 다음 명령으로 한 색상의 장면을 실행한다.

```bash
export PYTHONPATH="$HOME/RoboDK/Python${PYTHONPATH:+:$PYTHONPATH}"
python3 simulation/robodk/scripts/loading_cell.py run RED
```

`GREEN`과 `BLUE`를 선택할 수 있다. 반복 시 `reset`을 실행하면 가상
블록·벨트·로봇팔·도킹 프레임을 초기화한다. `verify`는 세 색상 순서로
각각 독립 시험을 실시한다.

```bash
python3 simulation/robodk/scripts/loading_cell.py reset
python3 simulation/robodk/scripts/loading_cell.py verify
```

장면을 재생성하려면 기존 적재 작업 셀을 닫고 원본 Dobot 모델을 다운로드한
뒤 별도의 파일 이름을 지정한다.

```bash
curl -fL https://cdn.robodk.com/downloads-library/library-robots/Dobot-Magician.robot -o /tmp/Dobot-Magician.robot
python3 simulation/robodk/scripts/loading_cell.py build --robot-file /tmp/Dobot-Magician.robot --output /tmp/logistics_loading_test.rdk
```

검증에 사용한 Dobot 모델 SHA-256은
`5def5f29f54641560292c90ea74ec8de61dae24470ec92d67d2562b939916347`이다.

### 검증 결과 (SIM)

RoboDK 6.2.6에서 장면 저장·재개방 후 RED·GREEN·BLUE 각각에 대해 SO-ARM
투입, 190 mm 이송·정지, Dobot 집기·운반·적재 및 초기 자세 복귀를 검사해
통과했다. 이동 중인 벨트와 10 mm 이탈한 도킹 자세에서 적재를 거절했다.
다른 색상은 초기 위치를 유지했으며, 적재 후 벨트가 정지 상태인 것과
블록의 적재함 자세 유지 및 Dobot TCP와 적재 지점의 179.5 mm 수평 이격을
확인했다. RED 전체 애니메이션도 재현했다.

- [초기 배치](../../docs/experiments/robodk-loading-initial.png)
- [컨베이어 도착](../../docs/experiments/robodk-loading-conveyor.png)
- [Dobot 운반](../../docs/experiments/robodk-loading-dobot-carry.png)
- [Waffle 적재 완료](../../docs/experiments/robodk-loading-complete.png)

물류 셀은 가상 물품 이동과 적재를 재현한다. 터틀봇 주행, ROS 2 Action
연동, 실제 비전 판정, 접촉력, 전체 경로 충돌 및 실물 동작 검증은 후속 범위다.
