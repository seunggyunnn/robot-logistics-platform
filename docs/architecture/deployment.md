# 장비 배치 계획

| 호스트 | 구성 |
|---|---|
| RPi 5 #1 | Electron 키오스크, Node.js 서버, SQLite, C++ Task Manager |
| RPi 5 #2 | TurtleBot3 Bringup, OpenCR, LiDAR |
| RPi 5 #3 | Dobot, 컨베이어, RGB-D 노드 |
| 노트북 #1 | SO-ARM101, 카메라, AI 추론 |
| 노트북 #2 | RoboDK, Bridge, SLAM, Nav2 |

서버가 FIFO 대기열을 관리한다. Task Manager는 한 번에 한 주문의 물리 작업을 조율한다.
실물 및 가상 장치는 같은 작업 규격을 사용한다. 장비별 명령 수신자는 한 번에 하나만 활성화한다.
Twin 모드에서는 실물 상태를 시각화하고 시뮬레이터가 실물로 명령을 내리지 않는다.

실물 연결 전에는 네트워크 통신, 장치 접근 권한, 정차 판정 및 로봇팔 이탈 확인 방법을 검증한다.
현재 저장소는 장비에 연결하지 않는다.
