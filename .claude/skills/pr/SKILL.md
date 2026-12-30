---
name: pr
description: 현재 브랜치를 dev로 보내는 PR을 만들 때. 확인을 돌리고 템플릿을 채운다.
---

# PR 만들기

1. `git fetch origin dev` 뒤 `git log origin/dev..HEAD --no-merges`로 담긴 커밋을 본다. 대상은 `dev`다. `dev` → `main`은 마일스톤이 끝났을 때만 한다.
2. 바뀐 쪽을 확인한다. C++은 `make test`, `make lint`, C#은 `make ctc`, 인프라는 해당 검사. 실패하면 PR을 만들지 않고 알린다.
3. 기능 구현이면 `/spec-check`를 한다.
4. `.github/PULL_REQUEST_TEMPLATE.md`를 읽고 그 제목대로 채운다.
   - 제목: `<타입>: <한국어 한 줄>`
   - 관련 이슈: `Closes #번호`. 번호는 브랜치 이름(`feat/#21-...`)에 있다
   - 확인한 방법: 실제로 실행한 명령과 결과만 적는다. 못 한 것은 못 했다고 쓴다
5. 제목과 본문을 보여 주고 확인을 받은 뒤 push하고 PR을 만든다. 이미 올리라고 했으면 묻지 않는다. 바꾼 내용에 맞는 라벨을 하나 붙인다.
6. 만든 뒤 본문을 다시 읽어 Claude 표시나 claude.ai 링크가 붙었으면 지운다.

병합은 경수 님이 하라고 할 때만 한다. `/next-feature`가 만든 PR은 그 스킬의 병합 조건을 따른다.
