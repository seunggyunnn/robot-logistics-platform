#!/usr/bin/env bash
# One-time bootstrap for the original SSAFY project. Run only after checking origin.
set -euo pipefail
cd "$(dirname "$0")/../.."
stop() { echo "$1" >&2; exit 1; }
expected=04467e403762cc414736f79105b545eb7358cf47
url=https://lab.ssafy.com/ges020413/robot-logistics-platform.git
[[ -d .git && $(git branch --show-current) == main ]] || stop '프로젝트의 main 브랜치에서 실행하세요.'
[[ $(git remote get-url origin) == "$url" && $(git remote get-url --push --all origin) == "$url" ]] || stop 'origin 주소가 달라 중단합니다.'
[[ -z $(git status --porcelain) ]] || stop '커밋되지 않은 변경이 있습니다. 먼저 작업을 정리하세요.'
git fetch --no-tags origin refs/heads/master
[[ $(git rev-parse FETCH_HEAD) == "$expected" ]] || stop '원격 master가 초기 상태에서 변경되었습니다. 먼저 변경 사항을 확인하세요.'
[[ $(git ls-tree -r --name-only "$expected") == README.md ]] || stop '원격 파일 목록이 변경되었습니다.'
remote_main=$(git ls-remote --heads origin refs/heads/main)
[[ -z "$remote_main" ]] || stop '이미 main이 있습니다. 기존 브랜치를 확인하세요.'
if ! git merge-base --is-ancestor "$expected" HEAD; then
    # The one verified upstream file is GitLab's initial README.
    git -c user.name='RLP Bootstrap' -c user.email='bootstrap@example.invalid' \
        merge --allow-unrelated-histories --no-edit -X ours "$expected" \
        -m 'chore(repo): GitLab 초기 README 이력 통합'
fi
git push --set-upstream origin HEAD:refs/heads/main
echo 'main 업로드 완료. GitLab에서 기본 브랜치를 main으로 선택하세요.'
