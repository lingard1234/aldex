# 기획 문서 지도

기획과 명세서의 원본은 노션이다. 내용을 저장소에 복사하지 않고, 작업할 때 해당 페이지를 연다. 여기에는 어디를 볼지만 적는다.

| 문서 | 언제 보나 |
| --- | --- |
| [기능명세서](https://app.notion.com/p/43da151fdd4c81109999ef97750501ee) | 기능을 만들거나 고칠 때. 입력값, 처리 로직, 예외 처리, 출력값 |
| [PMC 상태 머신 명세서](https://app.notion.com/p/43da151fdd4c8149afa3fb628d601ffa) | `module/pmc`를 만질 때 필수. 상태표(2.1), 파라미터(2.2), 명령 허용표(2.3), 알람(4), 인터락(5), 인수 시험(6.1) |
| [PRD](https://app.notion.com/p/43da151fdd4c8194aae2c3e881900c06) | 범위를 판단할 때(3장), PC와 PLC 통신을 만들 때(9장) |
| [시스템 아키텍처](https://app.notion.com/p/43da151fdd4c81b0a6e7d17c8f0a968a) | 새 프로세스나 모듈, 통신 경로를 추가할 때 |
| [정밀 제어 설계](https://app.notion.com/p/43da151fdd4c8109914cfb7b9ad9e893) | PID, 압력, 밸브 타이밍 |
| [화면 설계](https://app.notion.com/p/43da151fdd4c812bb601c0a046867b95) | MMI. 동작 기준은 `prototype/mmi-v6.html` |
| [실험 계획](https://app.notion.com/p/43da151fdd4c8194b64fe62f028069c7) | E1~E15 실험 |
| [로드맵](https://app.notion.com/p/43da151fdd4c81deaeb4d4cb95a48ba8) | 이번 주에 할 일과 끝난 기준 |
| [트러블슈팅 DB](https://app.notion.com/p/43da151fdd4c812792d8dba20a8f6331) | 비슷한 문제를 겪었는지 볼 때, 새로 기록할 때(`/troubleshoot`) |

저장소 안의 문서: [기능 ID 지도](features.md), 설계 결정은 [docs/adr](../../docs/adr), 테스트와 명세서끼리 어긋난 값은 `docs/test-plan.md`.

## 문서끼리 다를 때

1. PMC 동작은 PMC 상태 머신 명세서가 기능명세서보다 우선이다.
2. `docs/test-plan.md`의 "명세서끼리 어긋난 값"에 있으면 그 표의 테스트 기준을 따른다.
3. 둘 다 아니면 고르지 말고 경수 님에게 묻는다. 정해지면 노션을 고치고, 테스트 계획 표에 있던 항목이면 지운다.
