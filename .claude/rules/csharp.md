---
description: C# 규칙 (CTC, MMI)
paths:
  - "ctc/**"
  - "mmi/**"
---

# C# (CTC, MMI)

- .NET 8, nullable 켬, 경고는 오류. 테스트는 xUnit.
- CTC는 순서와 판단만 맡는다. 밸브나 히터 출력을 직접 내지 않고, ms 단위 타이밍에 기대지 않는다.
- 스케줄러 결정은 스냅샷을 받아 결과를 돌려주는 순수 함수로 둔다. 같은 스냅샷이면 같은 결정이 나와야 한다.
- 데드락과 작업자 대기를 구분한다(SCH-DL-01, SCH-WO-01).
- ViewModel과 서비스는 Avalonia를 참조하지 않는 순수 .NET 라이브러리에 둔다. View만 Avalonia를 안다.
- 거절된 명령은 사유 코드를 화면까지 전달한다. "실패"만 보여 주지 않는다.
- `dotnet format ctc/Aldex.Ctc.Tests --verify-no-changes`가 CI에서 돈다.
