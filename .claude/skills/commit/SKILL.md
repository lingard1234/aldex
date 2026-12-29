---
name: commit
description: 변경사항을 이 저장소의 커밋 규칙에 맞춰 커밋할 때.
---

# 커밋

1. `git status --short`와 `git diff`를 본다. 성격이 다른 변경이 섞였으면 나눠 커밋한다.
2. 현재 브랜치가 `main`이나 `dev`면 멈추고 작업 브랜치로 옮기자고 한다.
3. 비밀값 파일(`terraform.tfvars`, `*.tfstate`, `secrets.*.env`, `mqtt-passwd`, `kubeconfig.*`)은 빼고 알린다.
4. `git add <파일>`로 이름을 적어 스테이징한다.
5. 작성자를 확인한다. `git config user.name`과 `user.email`이 `Kyungsoo Ko`, `lingard1234@users.noreply.github.com`이 아니면 이 저장소에만(`git config --local`) 맞춘다.
6. 메시지를 쓴다.

   ```
   <타입>: <한국어로 무엇을 했는지 한 줄>

   - 이유나 알아야 할 점 (필요할 때만)
   ```

   타입은 `feat` `fix` `refactor` `test` `docs` `chore` `style`. 스코프 괄호는 쓰지 않고 "~ 추가", "~ 구현", "~ 수정"으로 끝낸다.
7. 메시지를 보여 주고 확인을 받은 뒤 커밋한다. 경수 님이 이미 커밋까지 하라고 했으면 묻지 않는다.

`Co-Authored-By`, `Claude-Session`, "Generated with Claude Code"는 넣지 않는다. `--no-verify`를 쓰지 않는다.
