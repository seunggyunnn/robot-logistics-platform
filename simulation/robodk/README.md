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

현장 사진 `IMG_0132.JPG`·`IMG_0133.JPG`의 상부 시점과 나머지 네 사진을
비교해 상대 배치를 조정했다. SO-ARM 기준 원점에서 컨베이어는 -Y 방향이고,
Dobot은 컨베이어 끝에, Waffle은 Dobot의 -X 방향 옆에 배치한다.
상부 사진의 오른쪽은 전역 -X, 위쪽은 전역 -Y에 해당한다. 좌표는 사진에서
확인한 위치 관계를 재현하도록 정한 가상 추정값(mm, degree)이다.

| 장비 | 전역 기준 X, Y (mm) | 방향 (°) |
|---|---:|---:|
| SO-ARM101 베이스 | 0, 0 | 0 |
| 컨베이어 중심 | 123.85, -228.43 | 0 |
| Dobot 베이스 | 124, -540 | 135 |
| Waffle 도킹 | -245, -540 | 180 |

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

### 최초 배치 검증 기록 (SIM)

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

물류 셀은 가상 물품 이동과 적재를 재현한다. 터틀봇 주행은 아래 배송 셀에서
진행한다. 실제 비전 판정, 접촉력, 전체 경로 충돌 및 실물 동작은 별도 검증해야 한다.

## TurtleBot3 배송 및 수령 후 복귀 (SIM-003)

[배송 장면](stations/logistics_delivery_cell.rdk)은 통합 적재 셀에 가상
키오스크 A, 수령함 및 주행 통로를 추가했다. [배송 설정](config/delivery_cell.json)에
가상 경로, Waffle 바퀴 치수, 보수적 2D 점유 영역과 장비·키오스크 금지 영역을
기록했다. RoboDK 전역 좌표계에서 mm 및 degree 단위를 사용한다.

- 적재 지점 `(-245, -540, 180°)`에서 출발한다. 장비 옆으로 이동한 뒤
  장비 영역을 돌아 키오스크까지 이동한다.
- 직진 및 제자리 회전을 거쳐 키오스크 `(620, -1500, -90°)`에 도착한다.
- 편도 주행 길이는 2,635 mm이다. 차동 구동 기구학으로 좌우 바퀴 회전을 모사하며
  적재함에 부착한 블록은 차량과 함께 이동한다.
- 키오스크 도착 시 `WAIT_RECEIPT` 상태를 유지하고 화면을 녹색으로 표시한다.
- 동일 주문 ID의 수령 확인 후 가상 수령함에 물품을 옮긴 다음 역방향 주행으로
  적재 지점과 정렬 자세까지 복귀한다.

### 실행

RoboDK에서 `stations/logistics_delivery_cell.rdk`를 열고 Simulation 모드에서
저장소 루트의 터미널로 아래 명령을 실행한다.

```bash
export PYTHONPATH="$HOME/RoboDK/Python${PYTHONPATH:+:$PYTHONPATH}"
python3 simulation/robodk/scripts/delivery_cell.py dispatch GREEN O-SIM-001
python3 simulation/robodk/scripts/delivery_cell.py status
```

배송이 끝나면 `dispatch` 프로세스는 종료되고 장면은 `WAIT_RECEIPT`에 머문다.
같은 RoboDK 장면을 열린 상태로 유지한 후, 사용자 수령을 모사할 때 일치하는
주문 ID를 지정한다.

```bash
python3 simulation/robodk/scripts/delivery_cell.py receive O-SIM-001
python3 simulation/robodk/scripts/delivery_cell.py status
```

상태 및 해당 주문의 전이 위치는 열린 장면의 `RLP_SIM_DELIVERY_STATE` 파라미터에
기록된다. 처음 저장된 장면은 IDLE 상태다. 새 시연은 명시적으로 `reset`을
실행해 초기화한다. 중복 명령 및 잘못된 주문 ID의 수령을 거절한다.
실행 중 다른 CLI 변경 명령은 로컬 잠금으로 차단한다.
독립 검증을 수행하려면 `verify`를 실행한다.

```bash
python3 simulation/robodk/scripts/delivery_cell.py reset
python3 simulation/robodk/scripts/delivery_cell.py verify
```

장면 재생성에는 앞 절에서 내려받은 Dobot Magician 원본 `.robot` 파일을 사용한다.
현재 배송 셀을 닫고 별도의 출력 파일을 지정한다.

```bash
python3 simulation/robodk/scripts/delivery_cell.py build --robot-file /tmp/Dobot-Magician.robot --output /tmp/logistics_delivery_test.rdk
```

### 최초 배치 검증 기록 (SIM)

RoboDK 6.2.6에서 장면 저장·재개방 후 RED·BLUE의 독립 배송·수령·복귀
시험을 통과했다. 왕복 각 방향 57개 샘플에서 가상 점유 영역을 검사했다.
도착 전 수령, 다른 주문 ID, 중복 수령, 실행 중 신규 배송 명령을 거절했다.
수령 대기 시 차량과 블록은 유지되고 복귀 후 좌우 바퀴와 초기 도킹 자세는
원래 상태와 일치했다. GREEN은 별도 `dispatch`와 `receive` 명령으로
애니메이션 실행했으며 잘못된 수령 전후 상태가 동일함을 확인했다.

- [초기 장면](../../docs/experiments/robodk-delivery-initial.png)
- [키오스크 수령 대기](../../docs/experiments/robodk-delivery-wait.png)
- [수령 및 복귀 완료](../../docs/experiments/robodk-delivery-complete.png)
- [GREEN 주문 상태와 위치 기록](../../docs/experiments/robodk-delivery-green-history.json)

이 단계는 가상 고정 경로와 2D 점유 영역을 사용한다. Nav2, 실제 지도·LiDAR 기반
주행 및 장애물 회피, 상위 주문 서버와 ROS 2 Action 연동, 실물 검증은 후속 범위다.

## 현장 사진 배치 재검증 (SIM-002, SIM-003)

RoboDK 6.2.6에서 변경된 배치의 적재 셀과 배송 셀을 생성하고 두 장면을
저장·재개방했다. RED·GREEN·BLUE 각각에 대해 적재와 전체 주문 배송·수령·복귀
검사를 통과했다. Dobot 복귀 시 TCP와 적재 지점의 수평 이격은 161.6 mm였다.
도킹 불일치 및 벨트 이동 중 적재, 도착 전·타 주문·중복 수령과 중복 배송을
거절했다. 편도 2,635 mm 경로의 각 방향 96개 위치 표본에서 가상 점유 영역을
검사했으며 장비 영역·키오스크 침범과 바닥 이탈 경로를 거절했다.

- [현장 사진 기준 적재 배치](../../docs/experiments/robodk-photo-layout-loading.png)
- [현장 사진 기준 전체 배송 배치](../../docs/experiments/robodk-photo-layout-delivery.png)

실측 좌표 보정, 전체 형상 충돌, 실제 장비 및 ROS 2·Nav2 연동은 미검증이다.
