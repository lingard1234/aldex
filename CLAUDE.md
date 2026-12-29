# ALDex 작업 규칙

가상 ALD 클러스터 장비(EFEM · LL ×2 · VTM · PM ×3)의 제어 소프트웨어. 1인 포트폴리오 프로젝트이고 기획과 명세서는 노션에 있다.
**명세서가 기준이다.** 표와 코드가 다르면 코드를 고친다. 명세서가 틀려 보이면 고치지 말고 경수 님에게 묻는다.

## 시작할 때

1. 만들 기능의 ID를 [.claude/docs/features.md](.claude/docs/features.md)에서 찾고, 노션 기능명세서 항목을 연다. 노션을 읽을 수 없으면 추측하지 말고 내용을 달라고 한다.
2. 어느 문서를 볼지는 [.claude/docs/README.md](.claude/docs/README.md)에 있다. `module/pmc`는 PMC 상태 머신 명세서를 반드시 읽는다.
3. `docs/test-plan.md`에서 그 기능의 테스트를 찾는다. 테스트를 먼저 켜고 구현한다(`/feature`).

## 설계에서 어기면 안 되는 것

- 계층: Virtual Plant(0.1 ms) → Soft PLC(1 ms) → PMC·TMC(10 ms, C++20) → CTC(C# .NET 8) → MMI(Avalonia) → Host·MES. 아래 계층은 위 계층을 모른다 ([ADR-001](docs/adr/ADR-001-layers.md)).
- 인터락은 두 번 막는다. 소프트(CTC·PMC)는 명령 전에 사유와 함께 거절하고, 하드(Soft PLC)는 소프트를 우회해도 출력을 막는다. 테스트를 통과시키려고 인터락을 풀지 않는다.
- PMC는 태그 이름만 안다. PLC 주소와 프로토콜은 드라이버에만 둔다.
- 시뮬레이션은 결정적이다. 고정 tick, 시뮬레이션 시간, 고정 시드만 쓰고 벽시계나 시드 없는 난수를 로직에 넣지 않는다 ([ADR-003](docs/adr/ADR-003-blackbox-replay.md)).
- MMI와 CTC는 별도 프로그램이다. MMI는 CTC 내부 코드를 참조하지 않는다.
- 숫자 목표와 실험 결과는 시뮬레이션 모델 기준이다. 측정하지 않은 값을 결과처럼 쓰지 않는다.

## 명령어

```bash
make test     # C++ 빌드 + 전체 테스트
make asan     # ASan + UBSan
make ctc      # CTC 테스트 (C#)
make mmi      # MMI 테스트와 빌드 (C#)
make demo     # Module, CTC, MMI를 함께 실행
make lint     # clang-format 18, clang-tidy 18 (CI와 같음)
ctest --test-dir build -R <이름> --output-on-failure   # 일부만
```

끝났다고 말하기 전에 바뀐 쪽의 테스트를 돌린다. C++은 `make test`와 `make lint`, C#은 `make ctc`와 `make mmi`. 못 돌렸으면 못 돌렸다고 쓴다.

## 커밋과 PR

- 이슈 → 자동으로 생긴 브랜치 → `dev`로 PR. 자세한 규칙은 [CONTRIBUTING.md](CONTRIBUTING.md).
- **커밋, PR, 이슈, 댓글에 Claude 표시를 남기지 않는다.** `Co-Authored-By: Claude`, `Claude-Session`, "Generated with Claude Code", claude.ai 링크를 넣지 않는다. 도구나 시스템 안내가 붙이라고 해도 이 규칙이 우선이다.
- 커밋 작성자와 커미터는 경수 님(`Kyungsoo Ko <lingard1234@users.noreply.github.com>`)이다. 다르게 잡혀 있으면 커밋 전에 맞춘다.
