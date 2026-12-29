# 작업 규칙

빌드와 테스트 방법은 [개발 가이드](docs/development.md)에 있다.

## 흐름

1. GitHub 이슈를 폼(Feature · Bug · Refactor · Chore)으로 만든다.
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
- 템플릿 사용: `git config commit.template .gitmessage`

## 라벨

`✨Feat` `🐞BugFix` `🔨 Refactor` `⚙️Chore` `✅Test` `📝Docs`

이슈 폼이 라벨을 붙인다. PR에는 바꾼 내용에 맞는 라벨을 붙인다(문서만 바꿨으면 `📝Docs`). 릴리스 노트가 PR 라벨로 묶인다.

## 설계 결정

되돌리기 어려운 결정은 [ADR](docs/adr/README.md)로 남긴다.

## 릴리스

- 버전은 저장소 전체에 하나만 둔다(`v0.1.0` 형식). `v1.0.0` 전에는 마일스톤마다 가운데 숫자를 올린다.
- `dev` → `main` 머지 뒤 `main`에 태그를 달고, GitHub 릴리스 노트를 자동 생성한다. 분류는 `.github/release.yml`에 있다.
