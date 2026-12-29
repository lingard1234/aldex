# 작업 규칙

도착까지(BYARRIVAL_BE)와 같은 규칙을 쓴다. Jira 대신 노션 기능명세서의 기능 ID를 쓴다.

## 흐름

1. GitHub 이슈를 폼(Feature · Fix · Bug · Refactor · Chore)으로 만든다.
2. 워크플로가 `dev`에서 `{타입}/#{이슈번호}-{설명}` 브랜치를 만들고 이슈에 댓글로 알려준다.
3. 브랜치에서 작업 → `dev`로 PR (PR 템플릿 작성, CI 통과) → 머지.
4. 마일스톤(로드맵 주차)이 끝나면 `dev` → `main`.

CI는 바뀐 폴더에 맞는 것만 돈다(C++, C#, 인프라). 새 코드 폴더를 만들면 `.github/scripts/changed-areas.sh`에 추가한다. 추가하기 전에는 C++과 C#이 모두 돈다.

## 커밋 메시지

```
<타입>: <한국어로 무엇을 했는지 한 줄>
```

- 타입: `feat` `fix` `refactor` `test` `docs` `chore` `style`
- 스코프 괄호는 쓰지 않는다. 문장은 "~ 추가", "~ 구현", "~ 수정"으로 끝낸다.
- 문서만 바꾸면 제목 끝에 `[skip ci]`.
- 템플릿 사용: `git config commit.template .gitmessage`

## 라벨

`✨Feat` `🐞BugFix` `🔨 Refactor` `⚙️Chore` `✅Test` `📝Docs`
