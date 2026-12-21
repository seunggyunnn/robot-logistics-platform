# 문제 기록

## Ubuntu 22.04에서 Python 패키지 빌드 실패

사용자 영역 setuptools 79.0.1에서 시스템 packaging과 함께 빌드할 때
`canonicalize_version() got an unexpected keyword argument 'strip_trailing_zero'`가 발생했다.
빌드 프로세스에서 사용자 site-packages를 제외한 뒤 시스템 setuptools 59.6.0과 packaging 21.3으로 확인했다.
재검증은 저장소 루트에서 `bash scripts/setup/build.sh`를 실행한다.

## 새 문제를 기록할 때

발생 환경, 재현 순서, 증상, 원인, 조치, 재검증 결과, 남은 제약을 기록한다.
