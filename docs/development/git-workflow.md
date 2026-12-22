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

## 매 작업 시작

저장소 루트에서 아래 명령으로 현재 상태부터 확인한다. 원격 조회 전후를 구분한다.

```bash
git status -sb
git diff --stat
git diff --cached --stat
git ls-files --others --exclude-standard
git branch -avv
git worktree list
git log -3 --oneline --decorate
git remote -v
```

1. [인수인계 기록](handoff.md)과 비교한다. 같은 작업의 연속이면 해당 브랜치에서 이어간다. 아직 커밋하지 않은 코드를 다른 작업으로 이월하지 않는다. 다른 사람의 변경과 겹치면 해당 부분만 확인을 요청한다.
2. 새 작업이면 GitLab 원격 주소를 확인한 후 `git fetch origin`으로 원격 참조를 갱신한다. 깨끗한 작업 폴더에서 아래 예시처럼 진행한다. 브랜치 이름은 작업에 맞춰 바꾼다.

```bash
git switch main
git merge --ff-only origin/main
git switch -c feat/server
```

3. 원격 조회 실패, origin/main 부재, 로컬 main의 독자 커밋 또는 이력 분기가 있으면 강제로 맞추지 않는다. 마지막으로 확인한 기준과 차이를 기록한다. 이미 사용 중인 작업 폴더는 그대로 두고 독립 작업에는 별도 worktree를 사용한다. 선행 변경을 포함한 브랜치를 쓸 경우 의존하는 MR과 병합 순서를 기록한다.

## 매 작업 완료

1. 한 기능, 한 수정, 한 문서 작업 단위로 검증한다. 공통 규격을 바꾸면 송수신자와 Mock에 미치는 영향도 확인한다. [인수인계 기록](handoff.md)에 결과와 다음 행동을 남긴다. 병렬 개발 시 각 브랜치에서 자기 항목만 추가하고 병합 시 양쪽 기록을 보존한다.
2. 변경 내용을 검토하고 파일을 명시한다. 아래는 기존 스테이징이 비어 있고 두 파일이 이번 작업에만 속할 때의 예시다. 같은 파일에 기존 수정이 섞였으면 `git add -p`로 이번 변경만 고른다. 다른 사람이 이미 스테이징한 내용은 취소하거나 함께 커밋하지 않는다.

```bash
git diff --check
git diff -- apps/server/src/order.js docs/development/handoff.md
git add -- apps/server/src/order.js docs/development/handoff.md
git diff --cached --check
git diff --cached --stat
git diff --cached
```

3. 의도한 변경만 포함되었고 관련 검사가 통과했으면 별도 요청 없이 로컬 커밋한다. 예시는 아래와 같다. 검증 불가 범위를 명시하고 필수 검사가 실패하면 수정 후 다시 검증한다. 작성자 정보가 없으면 임의의 사람이나 팀원 정보를 사용하지 않는다.

```bash
git commit -m "feat(server): 주문 중복 접수 방지"
git log -1 --oneline
git status -sb
```

4. 작업 결과에 브랜치, 해시, 테스트와 미검증 범위, 남은 변경, 원격 반영 여부를 적는다. 새 커밋의 해시는 완료 보고에 남긴다. 해시를 기록하기 위해 문서만 다시 커밋하지 않는다.

## GitLab 공유

- 원격 공유를 요청받은 경우에만 해당 작업 브랜치를 `git push -u origin 브랜치명`으로 올린다. MR을 요청받으면 `main` 대상으로 열고 `.gitlab/merge_request_templates/Default.md`의 세 항목을 채운다. 토큰이나 인증 정보는 기록하지 않는다.
- 공통 인터페이스는 상대방 검토를 거친다. MR 생성과 병합은 별도 작업이다. 사용자가 요청한 경우에만 병합한다. 시연 태그도 명시적으로 요청받은 경우 실제 성공한 커밋에만 붙인다.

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
