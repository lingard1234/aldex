# 테스트 계획

앞으로 만들 기능의 테스트를 명세서 기준으로 먼저 적어 둔 문서입니다. W2~W5 항목은 코드에 등록되어 있고, 기능이 생기기 전까지 `Skipped`로 나옵니다.

## 쓰는 방법

1. 만들 기능의 ID로 테스트를 찾습니다. 예: `ctest --test-dir build -R PLC02`, C#은 `dotnet test ctc/Aldex.Ctc.Tests --filter JobPlanTests`. 이름에 ID가 없는 테스트는 아래 표의 파일에서 찾습니다.
2. `ALDEX_PLANNED("W3", "기대 결과")`를 지우고 실제 검증을 씁니다. C#은 `[Fact(Skip = ...)]`에서 `Skip`을, `acceptance_test.cpp`는 `ALDEX_TODO`를 지웁니다.
3. 실패하는 것을 확인한 뒤 기능을 구현해 통과시킵니다.
4. 그 기능의 테스트가 모두 켜지면 파일 이름에서 `_plan`(C#은 `Plan`)을 뺍니다. C++은 그 폴더 `CMakeLists.txt`의 파일 이름도 함께 바꿉니다.

버그를 고칠 때는 그 버그를 재현하는 테스트를 먼저 추가합니다.

## W1~W5: 코드에 등록한 테스트

| 주차 | 대상 (기능 ID) | 파일 | 개수 |
| --- | --- | --- | --- |
| W1 | PM 상태 머신 무작위 명령 (PMC 명세 2장) | [`pm_random_test.cpp`](../module/pmc/tests/pm_random_test.cpp) | 1 (구현) |
| W2 | 물리 모델, 시간 모드, 고장 주입 (PLT-01, 02, 04~06) | [`plant_plan_test.cpp`](../field/plant/tests/plant_plan_test.cpp) | 25 |
| W2 | 레시피 변환과 실행 (PMC-01) | [`recipe_plan_test.cpp`](../module/pmc/tests/recipe_plan_test.cpp) | 9 |
| W2~W4 | PC와 PLC 통신 (PIF-01~05) | [`plc_interface_plan_test.cpp`](../module/pmc/tests/plc_interface_plan_test.cpp) | 27 |
| W3~W4 | Soft PLC, 하드 인터락, 블랙박스 (PLC-01~04, 07, IPC-01, BBX-01, 02) | [`plc_plan_test.cpp`](../field/plc/tests/plc_plan_test.cpp) | 34 |
| W4 | FDC, 알람, 정비 (PMC 명세 4, 6, 8장) | [`fdc_alarm_plan_test.cpp`](../module/pmc/tests/fdc_alarm_plan_test.cpp) | 22 |
| W5 | 로봇, 로드락 (TMC-02, 03) | [`tmc_plan_test.cpp`](../module/tmc/tests/tmc_plan_test.cpp) | 7 |
| W5 | 잡, 스케줄러, 알람 집계 (JOB-01, 02, SCH-01, 02, ALM-01, 03, SYS-02) | [`ctc/Aldex.Ctc.Tests/`](../ctc/Aldex.Ctc.Tests) | 22 |
| W2~W8 | 장비 전체 시나리오 (TC-01~14) | [`acceptance_test.cpp`](../module/pmc/tests/acceptance_test.cpp) | 14 |

## W6 이후: 시작할 때 등록할 테스트

화면과 서비스는 프로젝트가 아직 없어 항목만 적습니다.

| 주차 | 대상 | 확인할 것 |
| --- | --- | --- |
| W6 | MMI (UI-01, 02, 04) | CTC가 끊기면 조작 버튼 비활성, 원인이 남은 알람은 CLEAR 거절 사유 표시, 데이터가 빠진 구간은 선을 끊어 표시. ViewModel만 테스트 |
| W7 | HSMS, SECS-II (GEM-01~05) | 임의 메시지를 인코딩하고 디코딩하면 원본과 같음, T3·T7 초과 처리, Local 상태에서 원격 명령 거절 |
| W7 | MES (MES-01, 02) | 같은 이벤트를 두 번 받아도 한 번만 저장, 순서가 뒤바뀐 이벤트 정렬, HCACK 거절 처리 |
| W8 | 리플레이 (BBX-03) | 덤프를 다시 넣으면 같은 알람 (TC-14) |
| W9 | MC 3E, Modbus TCP (PIF-06, PLC-06) | 프레임 바이트가 규격과 같음, 드라이버를 바꿔도 인수 시험 통과 (PIF-T4), 잘못된 요청에 예외 코드 |
| W10 | PID, 자동 튜닝 (PLC-05, PMC-03, 04) | 안티와인드업, 자동·수동 전환 때 출력 튐 없음, 센서 단선 때 출력 0 |
| W11 | 로봇 모션, 밸브 보정 (TMC-01, PMC-05) | 저크 한계 준수, 추종 오차 1 mm 초과 때 정지, 보정 뒤 펄스 폭 오차 감소 |
| W12 | 스케줄러 S2, S3 (SCH-03, 04, 06) | Q-time 임박 순서, 로드락 한 개가 고장 나도 계속, 빠른 모드와 전체 모드의 WPH 차이 3% 이내 |
| W13~W14 | 두께 모델, R2R, FDC 확장 (R2R-01, RCP-02, FDC-02, 03) | 보정폭 ±5% 제한, 이상치 제외, 정상 데이터 오탐율 |
| W15~W16 | 권한, 레시피 버전, 스풀 (SYS-01, RCP-01, GEM-07) | 5회 실패 때 잠금, 실행 중 레시피 수정 거절, 100번 끊어도 유실 0 |

## 명세서끼리 어긋난 값

테스트를 쓰면서 찾았습니다. 정해지기 전에는 아래 "테스트 기준"을 따릅니다.

| 항목 | 어긋난 내용 | 테스트 기준 |
| --- | --- | --- |
| PLC가 PC 끊김을 판단하는 시간 | PIF-05와 PRD 9.4는 1초, PLC-07은 500 ms | 1초 |
| 같은 알람 반복 | PMC 명세 4.2는 활성 중이면 횟수만 증가, ALM-01은 1초 안의 반복만 묶음 | PMC 명세 |
| 알람 등급 | PMC 명세는 3개(ALARM, WARNING, INFO), ALM-01은 Fault까지 4개 | PMC는 3개, CTC는 4개 |
| 하드 인터락 위치 | PLC-01은 스캔의 첫 작업, PLC-03은 출력 직전 | 출력 직전 |
| 하드 인터락 개수 | PLC-03은 15개 이상, PMC 명세 5.1에 적힌 것은 6개 | 적힌 6개 |
| 레시피 스텝 수 | 로드맵은 9스텝, 스텝 목록은 명세에 없음 | 한 사이클 4스텝 순서만 확인 |
