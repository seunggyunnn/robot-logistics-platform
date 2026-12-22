# 오류 및 처리 규칙 v1

`TaskStatus`의 문자열 상수를 사용한다. OK는 정상 처리다. 누락된 결과나 알 수 없는 코드는 성공으로 보지 않는다. 설명용 message는 사람이 읽고, 프로그램은 error_code로 분기한다.

| 코드 | 발생 조건 | 처리 |
|---|---|---|
| INVALID_REQUEST | 버전, 필드, 색상, 목적지 또는 중복 키 내용 오류 | 요청 거절 |
| OUT_OF_STOCK | 예약 가능한 재고 없음 | 주문 생성 거절 |
| BUSY | 이미 다른 주문 수행 중 | 새 작업 거절, 기존 작업 유지 |
| NOT_READY | 시작 전 장비, 설정, 지도 또는 서버 미준비 | 시작 보류 |
| ORDER_MISMATCH | 주문과 키오스크 불일치 | 요청 거절 |
| INVALID_STATE | 수령 시점이나 해제 순서 오류 | 요청 거절 |
| PICK_FAILED | SO-ARM 투입 실패 | ERROR |
| TRANSFER_FAILED | 벨트 이송 또는 정지 실패 | ERROR |
| DOCK_INVALID | 허용 시간 내 정렬 실패 또는 적재 중 정차 이탈 | ERROR |
| VISION_INVALID | 필요한 표본의 시각, 색상, 위치 또는 유효성 문제 | 동작 차단, 판정 기한 초과 또는 동작 중 필수 조건 상실 시 ERROR |
| LOAD_FAILED | 두봇 적재 실패 | ERROR |
| NAV_FAILED | 배송 또는 복귀 주행 실패 | ERROR, 수령 내역 보존 |
| GOAL_REJECTED | 시작한 작업의 장비가 Goal 거부 | ERROR |
| TIMEOUT | 수락 또는 동작 제한 시간 경과 | ERROR, 중단 요청 후 실물 확인 |
| CANCELED | 취소가 최종 확정됨 | ERROR, 실제 장비 상태 확인 |
| RESULT_UNKNOWN | 응답 유실, 모순된 확인값, 알 수 없는 결과 | ERROR, 재실행 금지 |
| CONNECTION_LOST | 장비 통신이 끊겨 동작 상태 확인 불가 | ERROR, 현장 확인 |

장비가 반환한 실패 원인은 보존한다. 단순 취소 요청과 취소 완료를 구분한다. 오류 해제 전에는 블록 위치, 컨베이어 정지, 두 로봇팔 위치, 터틀봇 상태를 확인하고 서버에서 주문과 재고를 대조한다. 불명확한 주문은 대기열에 자동으로 되돌리지 않는다.
