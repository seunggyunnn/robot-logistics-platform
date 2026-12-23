# logistics_so_arm

SO-ARM101의 색상 블록 투입을 담당할 패키지다.

ROS 2 패키지 골격과 사용자가 수집한 RED·BLUE ACT 추론용 독립 스크립트를
포함한다. ROS 2 Action Server 연동과 GREEN 정책은 후속 개발 범위다.

## ACT 이관 파일

- `logistics_so_arm/act_{blue_zone_v2_30000,red_zone_v3_60000}_adaptive.py` — 색상별 추론 진입점
- `logistics_so_arm/act_{gripper,home,return}.py` — 파지, 홈 복귀, 기록 경로
- `logistics_so_arm/check_follower_bus.py` — 모터 및 캘리브레이션 검사
- `act_return_paths.json` — BLUE 50개, RED 98개 복귀 경로
- `calibration_backup/` — 원본 팔로워 암의 캘리브레이션 백업
- `models/` — 색상별 ACT 정책 가중치와 전후처리 설정·가중치
- [환경 설정 및 기존 실행 설명](uv_lock/README.md) — Python 3.10, LeRobot 0.4.4

사용자 요청에 따라 두 모델 및 전후처리 `.safetensors` 6개는 Git LFS로 공유한다.
브랜치를 가져온 뒤 Git LFS가 설치된 환경에서 `git lfs pull`을 실행해 파일을 받는다.
현재 소스 배치에서
`act_return.py`는 자신의 디렉토리에서 복귀 경로 JSON을 찾지만, 이관 JSON은
패키지 루트에 있다. 추론·자동 복귀 실행 전에 이 경로와 모델 로딩 경로를 정리해야
한다. 실물 실행과 ROS 2 Action 연동은 아직 검증하지 않았다.
