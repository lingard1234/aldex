#!/usr/bin/env bash
# 바뀐 파일 목록(stdin, 한 줄에 하나)을 읽어 어떤 CI를 돌릴지 cpp=, csharp= 로 출력한다.
# 여기에 없는 경로는 양쪽이 같이 쓰는 것일 수 있으므로 둘 다 돌린다. 새 폴더를 만들면 여기에 추가한다.
set -euo pipefail

cpp=false
csharp=false
while IFS= read -r file; do
  case "$file" in
    '') ;;
    # 빌드와 상관없는 것. 인프라는 infra-check.yml이 따로 검사한다.
    *.md | docs/* | prototype/* | infra/* | .gitignore | .gitmessage) ;;
    .github/ISSUE_TEMPLATE/* | .github/workflows/create-branch.yml) ;;
    .github/workflows/images.yml | .github/workflows/infra-check.yml) ;;
    # 아직 코드가 없는 서비스. 코드가 생기면 각자의 CI를 붙인다.
    host/* | services/*) ;;

    common/* | module/* | field/* | CMakeLists.txt | .clang-format | .clang-tidy) cpp=true ;;
    ctc/* | mmi/*) csharp=true ;;
    *) cpp=true csharp=true ;;
  esac
done
echo "cpp=$cpp"
echo "csharp=$csharp"
