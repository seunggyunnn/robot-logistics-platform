# GitLab 협업

## 최초 등록

최초 관리자만 초기 로컬 저장소에서 `bash scripts/setup/publish-main.sh`를 실행한다.
스크립트는 지정한 SSAFY 프로젝트의 처음 확인한 master 커밋과 파일 목록을 검사한다.
기존 README의 이력을 포함하고 작업용 README를 사용하는 main을 생성한다. master에는 쓰지 않는다.
이미 원격 main이 있거나 master가 변경되면 중단한다. 인증은 본인 Git 환경에서 진행한다.

생성 후 GitLab 설정에서 기본 브랜치를 main으로 지정하고 직접 푸시 제한 및 MR 병합 권한을 확인한다.
팀원은 프로젝트 Members에서 Developer로 추가한다.

## 팀원 시작

```bash
git clone -b main https://lab.ssafy.com/ges020413/robot-logistics-platform.git
cd robot-logistics-platform
git switch -c feat/so-arm
bash scripts/setup/build.sh logistics_so_arm
```

## 개발 사이클

1. 최신 main에서 기능별 브랜치를 만든다. 예를 들어 `feat/task-manager`, `feat/kiosk`, `fix/dobot`을 사용한다.
2. 담당 파일과 검사 결과를 확인하고 작업 단위로 커밋한다. 예시로 `feat(so-arm): 블록 투입 작업 구현`을 사용한다.
3. 작업 브랜치를 푸시하고 main 대상으로 MR을 만든다. 공통 인터페이스 변경은 상대방이 확인한다.
4. 실제로 시연에 성공한 커밋에만 태그를 붙인다.

같은 장비에서 브랜치 두 개를 병렬로 편집하려면 아래 예시처럼 작업 폴더를 분리한다.
실물 제어 프로세스는 동시에 실행하지 않는다.

```bash
git worktree add -b feat/task-manager ../rlp-task-manager main
git worktree add -b feat/kiosk ../rlp-kiosk main
```

## 환경 확인

빌드 스크립트는 해당 프로세스에만 PYTHONNOUSERSITE=1을 적용한다.
사용자 영역에 설치한 setuptools와 시스템 packaging의 버전 충돌을 피하기 위한 설정이다.
추론용 Python 환경은 별도로 관리한다. Git LFS는 서버 지원과 팀원 설치 여부를 확인한 뒤 설정한다.
