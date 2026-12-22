# logistics_interfaces

ROS 2 Humble의 C++과 Python에서 함께 사용하는 장비 Action 3종과 상태 메시지 2종이다. 주행에는 기존 Nav2 인터페이스를 사용한다.

[통신 규격](../../../docs/interfaces/ros2.md) · [작업 상태](../../../docs/architecture/task-state-machine.md) · [오류](../../../docs/interfaces/error-codes.md)

저장소 루트에서 정의를 확인하는 방법

```bash
bash scripts/setup/build.sh logistics_interfaces
source /opt/ros/humble/setup.bash
source ros2_ws/install/local_setup.bash
ros2 interface show logistics_interfaces/action/PickAndPlace
ros2 interface show logistics_interfaces/msg/VisionStatus
```

정의를 변경하면 양쪽 호스트에서 의존 패키지도 다시 빌드한다. 단독 인터페이스 빌드는 장비를 구동하지 않는다.
