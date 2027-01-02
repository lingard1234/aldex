# 테스트 계획

앞으로 만들 기능의 테스트를 명세서 기준으로 먼저 적어 둔 문서입니다. W2~W5 항목은 코드에 등록되어 있고, 기능이 생기기 전까지 `Skipped`로 나옵니다.

## 쓰는 방법

1. 만들 기능의 ID로 테스트를 찾습니다. 예: `ctest --test-dir build -R PLC02`, C#은 `dotnet test ctc/Aldex.Ctc.Tests --filter JobTests`. 이름에 ID가 없는 테스트는 아래 표의 파일에서 찾습니다.
2. `ALDEX_PLANNED("W3", "기대 결과")`를 지우고 실제 검증을 씁니다. C#은 `[Fact(Skip = ...)]`에서 `Skip`을, `acceptance_test.cpp`는 `ALDEX_TODO`를 지웁니다.
3. 실패하는 것을 확인한 뒤 기능을 구현해 통과시킵니다.
4. 그 기능의 테스트가 모두 켜지면 파일 이름에서 `_plan`(C#은 `Plan`)을 뺍니다. C++은 그 폴더 `CMakeLists.txt`의 파일 이름도 함께 바꿉니다.

버그를 고칠 때는 그 버그를 재현하는 테스트를 먼저 추가합니다.

## W1~W5: 코드에 등록한 테스트

| 주차 | 대상 (기능 ID) | 파일 | 개수 |
| --- | --- | --- | --- |
| W1 | PM 상태 머신 무작위 명령 (PMC 명세 2장) | [`pm_random_test.cpp`](../module/pmc/tests/pm_random_test.cpp) | 1 (구현) |
| W2 | 물리 모델, 센서 프로필 (PLT-01, 02, 05) | [`plant_plan_test.cpp`](../field/plant/tests/plant_plan_test.cpp) | 29 (28 구현) |
| W2 | 고장 주입기 (PLT-06의 1, 3) | [`fault_injector_test.cpp`](../field/plant/tests/fault_injector_test.cpp) | 13 (구현) |
| W2 | 고장 시나리오, 랜덤 고장, Module 연결 (PLT-06의 2, 4) | [`fault_scenario_test.cpp`](../field/plant/tests/fault_scenario_test.cpp), [`options_test.cpp`](../module/app/tests/options_test.cpp) | 20 (구현) |
| W2 | 로봇, 로드락 모델과 Module 연결 (PLT-03) | [`transfer_model_test.cpp`](../field/plant/tests/transfer_model_test.cpp), [`transfer_io_test.cpp`](../field/plc/tests/transfer_io_test.cpp), [`wafer_transfer_test.cpp`](../module/app/tests/wafer_transfer_test.cpp) | 30 (구현) |
| W2 | 가상 시간, 배속, 로그 헤더 (PLT-04의 1, 3, 4) | [`time_mode_test.cpp`](../field/plc/tests/time_mode_test.cpp) | 6 (구현) |
| W2 | 실제 시간 모드 (PLT-04의 2) | [`realtime_test.cpp`](../field/plc/tests/realtime_test.cpp) | 6 (구현) |
| W2 | 레시피 변환과 실행 (PMC-01) | [`recipe_test.cpp`](../module/pmc/tests/recipe_test.cpp), [`recipe_run_test.cpp`](../module/app/tests/recipe_run_test.cpp) | 31 (구현) |
| W2~W4 | PC와 PLC 통신 (PIF-01~05) | [`plc_interface_plan_test.cpp`](../module/pmc/tests/plc_interface_plan_test.cpp) | 27 |
| W3~W4 | Soft PLC, 하드 인터락, 블랙박스 (PLC-01~04, 07, IPC-01, BBX-01, 02, 04) | [`plc_plan_test.cpp`](../field/plc/tests/plc_plan_test.cpp) | 71 (56 구현) |
| W3 | PID와 히터 제어 (PLC-05) | [`pid_test.cpp`](../field/plc/tests/pid_test.cpp) | 15 (구현) |
| W4 | FDC, 알람, 정비 (PMC 명세 4, 6, 8장) | [`fdc_alarm_plan_test.cpp`](../module/pmc/tests/fdc_alarm_plan_test.cpp), [`pmc_alarm_test.cpp`](../module/pmc/tests/pmc_alarm_test.cpp), [`fdc_run_test.cpp`](../module/app/tests/fdc_run_test.cpp) | 46 (41 구현) |
| W3~W5 | 장애 반응 시간 (E17) | [`fault_response_plan_test.cpp`](../module/app/tests/fault_response_plan_test.cpp) | 6 (5 구현) |
| W5 | 로봇, 로드락 (TMC-02, 03) | [`tmc_test.cpp`](../module/tmc/tests/tmc_test.cpp) | 26 (구현) |
| W5 | 잡, 스케줄러, 알람 집계 (JOB-01, 02, SCH-01, 02, ALM-01, 03, SYS-02) | [`ctc/Aldex.Ctc.Tests/`](../ctc/Aldex.Ctc.Tests) | 51 (47 구현) |
| W2 | 주기와 출처 표시 (타이밍 모델) | [`timing_profile_test.cpp`](../module/app/tests/timing_profile_test.cpp) | 2 (구현) |
| W2~W8 | 장비 전체 시나리오 (TC-01~14) | [`acceptance_test.cpp`](../module/pmc/tests/acceptance_test.cpp) | 14 |

## 시작할 때 등록할 테스트

아직 코드에 등록하지 않아 항목만 적습니다.

| 주차 | 대상 | 확인할 것 |
| --- | --- | --- |
| W6 | MMI (UI-01, 02, 04) | CTC가 끊기면 조작 버튼 비활성, 원인이 남은 알람은 CLEAR 거절 사유 표시, 데이터가 빠진 구간은 선을 끊어 표시. ViewModel만 테스트 |
| W7 | HSMS, SECS-II (GEM-01~05) | 임의 메시지를 인코딩하고 디코딩하면 원본과 같음, T3·T7 초과 처리, Local 상태에서 원격 명령 거절 |
| W7 | MES (MES-01, 02) | 같은 이벤트를 두 번 받아도 한 번만 저장, 순서가 뒤바뀐 이벤트 정렬, HCACK 거절 처리 |
| W8 | 리플레이 (BBX-03) | 덤프를 다시 넣으면 같은 알람 (TC-14) |
| W9 | MC 3E, Modbus TCP (PIF-06, PLC-06) | 프레임 바이트가 규격과 같음, 드라이버를 바꿔도 인수 시험 통과 (PIF-T4), 잘못된 요청에 예외 코드 |
| W10 | 자동 튜닝, 압력 제어 (PMC-03, 04) | 튜닝 중 온도 상한에 가까워지면 중단, 압력 구간별 게인 |
| W11 | 로봇 모션, 밸브 보정 (TMC-01, PMC-05) | 저크 한계 준수, 추종 오차 1 mm 초과 때 정지, 보정 뒤 펄스 폭 오차 감소 |
| W12 | 스케줄러 S2, S3 (SCH-03, 04, 06) | Q-time 임박 순서, 로드락 한 개가 고장 나도 계속, 빠른 모드와 전체 모드의 WPH 차이 3% 이내 |
| W13~W14 | 두께 모델, R2R, FDC 확장 (R2R-01, RCP-02, FDC-02, 03) | 보정폭 ±5% 제한, 이상치 제외, 정상 데이터 오탐율 |
| W15~W16 | 권한, 레시피 버전, 스풀 (SYS-01, RCP-01, GEM-07) | 5회 실패 때 잠금, 실행 중 레시피 수정 거절, 100번 끊어도 유실 0 |

## 제어 성능과 장애 검증

README의 검증 목표를 어느 실험이 재는지 정리한 표입니다. 같은 주차에서는 여기에 나온 기능을 먼저 만듭니다. 값은 모두 시뮬레이션 모델 기준이고, 실제 시계로 재는 것은 E6과 E16뿐입니다. 결과에는 평균만 쓰지 않고 P95, P99, 최댓값을 함께 적습니다. 주기와 응답 시간의 근거는 [타이밍 모델](timing-model.md)에 있습니다.

| 검증 목표 | 재는 값 | 실험 | 필요한 기능 |
| --- | --- | --- | --- |
| 1 ms 주기 | 실행 시간 평균과 최대, 지터, 오버런, Deadline Miss | [E16](experiments/E16.md) (측정 도구 있음) | PLC-01, PLT-04 |
| 밸브 응답, 펄스와 퍼지 시간 | 명령부터 개폐까지, 시간 오차 P50, P95, P99 | E6 | PLT-02, PLC-04, PMC-05 |
| 온도 정확도 | 오버슈트, 정착 시간, 정상 상태 RMS, On/Off, PID, Cascade 비교 | [E8](experiments/E8.md) (Cascade 전) | PLT-01, PLC-05, PMC-03 |
| 압력, 유량 정확도 | 펄스 중 최대 편차, 정착 시간 | E9, E10 | PLT-02, PLC-05, PMC-04 |
| 로봇 | 위치 오차, 이동 시간 | E11 | PLT-03, TMC-01 |
| 장애 반응 | 감지 시간, 안전 상태 도달 시간 | [E17](experiments/E17.md) | 아래 표 |
| 원인 파악 | 원인 적중률, 원인을 찾는 데 걸린 시간, 리플레이 재현율 | E18 | 아래 설명 |
| 부하 | PM 1대와 3대에서 지터, CPU, 큐 깊이, 유실, 명령 지연 | E19 | PM 3대(W5), IPC-01, BBX-01 |

### E17: 장애가 났을 때 안전 상태까지 걸리는 시간

고장을 넣은 시각부터 감지(알람 또는 거절)까지, 그리고 안전 상태까지를 시뮬레이션 시간으로 잽니다. 기능이 생길 때 그 기능의 테스트와 함께 켭니다.

| 장애 | 기대 반응 | 시간 기준 | 근거 | 필요한 기능 |
| --- | --- | --- | --- | --- |
| 온도 센서 값이 450 ℃를 넘게 튀거나 단선 | 히터 출력 OFF | 다음 스캔(1 ms) | PLC-03 | PLT-06, PLC-03 |
| ALD 밸브가 열리지 않음 | FDC-MP-01, ALD 밸브 닫힘, POST | 두 번째 빠진 펄스 | PMC 명세 4.3, TC-03 | PLT-06, FdcMonitor |
| 공정 뒤 압력이 내려가지 않음 | PM-PD-01, HOLD, 게이트 차단 | 20초 | PMC 명세 2.1, TC-04 | PLT-02, AlarmManager |
| 대기 중 압력이 TM보다 높음 | PM-GI-01, DISABLED | 15초 | PMC 명세 2.1, TC-05 | PLT-02, AlarmManager |
| 순서가 틀린 명령 | 사유와 함께 거절, 상태와 출력 그대로 | 그 명령의 응답 | PMC 명세 2.3 | PLC-04 |
| CTC와 Module 사이 끊김 | CTC는 모듈을 Offline으로 표시하고 재연결 | 하트비트 1초, 3회 | SYS-02 | SYS-02 (`AlarmPlanTests.cs`) |

### E18: 로그가 원인을 맞히는지

알람이 나면 블랙박스 덤프에서 원인 보고서를 만듭니다(BBX-04). 가장 먼저 벗어난 신호, 알람, 인터락, 안전 출력을 시각 순서로 늘어놓고, 그때 실행 중이던 명령 ID를 붙입니다. 규칙만 쓰고, 벗어난 신호가 없으면 원인을 모른다고 적습니다.

고장 주입기(PLT-06)가 남긴 정답과 비교해 종류마다 잽니다.

| 재는 값 | 정의 |
| --- | --- |
| 원인 적중률 | 1순위가 정답인 비율, 상위 3개 안에 정답이 있는 비율 |
| 모름 비율 | 원인을 찾지 못했다고 답한 비율 |
| 감지 시간 | 고장 주입부터 첫 이탈 신호까지, 알람까지 |
| 보고서 생성 시간 | 알람부터 보고서까지 |

기준선은 "가장 먼저 울린 알람을 원인으로 보는 방법"입니다. 시각 순서가 앞선다고 반드시 원인은 아니므로, 틀린 경우를 고장 종류별로 함께 적습니다.

명세서에 없어서 제안으로 정한 것(경수 님 확인 전이라 바뀔 수 있음):

- CTC가 끊기면 Module은 현재 웨이퍼를 끝까지 처리하고, 다시 연결될 때까지 새 공정을 시작하지 않습니다. PMC와 PLC의 인터락은 계속 동작합니다.
- 히터 PID(PLC-05)를 로드맵의 W10에서 W3으로 당깁니다. 자동 튜닝(PMC-03)은 W10 그대로입니다.
- ALD, SEASON, MONITOR 중에 PLC가 펄스를 스스로 멈추면(인터락이 막았거나 테이블을 거부함) 알람 `PM-PLS-01`을 냅니다. ALD의 웨이퍼는 POST와 PUMP를 거쳐 PARTIAL로 끝내고, 반출한 뒤 DISABLED로 갑니다. SEASON과 MONITOR는 바로 DISABLED로 갑니다. PMC 명세 4.3에는 아직 이 코드가 없습니다.
- FDC-MP-01의 CLEAR 조건 "밸브 복구"는 그 밸브의 펄스가 다시 정상으로 나온 것으로 봅니다. ALD 밸브에는 PC가 읽는 센서가 없어서, 정비(START_PM)의 SEASON 펄스로 확인합니다. 그때까지 ENABLE은 `FAULT_ACTIVE`로 거절합니다.
- 펄스로 오른 압력이 퍼지가 끝나도 골든의 20% 이상 남아 있으면 그 펄스는 판정하지 않습니다. 정비의 리크 체크가 끝나면 챔버가 거의 비어 있어서, SEASON의 첫 사이클에는 가스가 채워지는 것만으로 압력이 오르기 때문입니다. 그래서 처음부터 고착된 밸브는 SEASON의 2, 3번째 사이클에서 찾습니다.
- "누설 해소"는 압력으로 판단합니다. HOLD와 LKHOLD에서는 0.05 Torr 이하, DISABLED에서는 이송실 압력 이하가 되면 해소된 것으로 봅니다.
- 연쇄 알람의 최초 원인(ALM-01의 3)은 울린 순서로 고릅니다. 알람이 울릴 때 같은 모듈에서 아직 해제되지 않은 가장 오래된 알람을 원인으로 봅니다. CTC의 알람은 모든 모듈에서 찾습니다. 순서만 보므로 틀릴 수 있고, E18의 기준선이 바로 이 방법입니다.
- Module을 다시 켜면 그 전에 켜져 있던 알람은 CTC가 `MODULE-RESTART`로 닫습니다. 그대로 두면 아무도 해제할 수 없어 Job을 시작할 수 없습니다. 고장이 남아 있으면 Module이 그 고장을 다시 검사할 때 새 알람을 냅니다. 밸브 고장처럼 펄스를 내야 알 수 있는 고장은 그때까지 알람이 없어 Job을 막지 못합니다.
- 알람 등급은 PMC의 것을 그대로 쓰고, Fault는 정의 파일에 없는 코드에만 씁니다. 복구 가이드 문구는 명세서의 CLEAR 조건을 풀어 쓴 것입니다.
- 얼라이너(TMC-04)가 없어서, 스케줄러가 얼라이너에 놓은 웨이퍼는 실제로는 제 슬롯에 그대로 있습니다. 로봇은 슬롯에서 로드락으로 바로 옮깁니다.
- FOUP 교체와 호스트가 없어서, `START`를 누르면 새 캐리어가 놓였고 호스트가 슬롯 맵을 확인한 것으로 봅니다.
- CTC는 명령을 보낸 기록이 아니라 센서로 동작이 끝났는지 판단합니다. 1초가 지나도 시작하지 않았으면 다시 보냅니다. 로봇이나 로드락이 `HOLD`면 다시 보내지 않습니다.
- 로봇이 멈추면 `TM-RB-01`, 로드락이 멈추면 `LL-PD-01`, 센서와 잡의 웨이퍼 위치가 1초 넘게 다르면 `TM-WL-01`을 내고 새 투입을 멈춥니다. `LL-PD-01`은 프로토타입의 코드이고 나머지는 새로 붙인 이름입니다. 로드락은 알람을 해제하면 다시 시도합니다.
- 이송 하나가 60초 안에 끝나지 않으면 `SCH-WO-01`로 작업자를 부릅니다. 로봇이 가는 중에 챔버가 DISABLED가 되면 게이트가 열리지 않아 계속 기다리기 때문입니다.
- FDC-PK-01은 웨이퍼마다 한 번, FDC-TV-01과 02는 기준을 새로 만들 때까지 한 번만 기록합니다. 프로토타입과 같습니다.

명세서에 없어서 테스트를 만들지 않은 것:

- 450 ℃보다 낮은 범위에서 센서 값이 갑자기 튀거나, +5 ℃처럼 어긋나거나, 한 값에 멈췄을 때의 감지 기준.

## 명세서끼리 어긋난 값

테스트를 쓰면서 찾았습니다. 정해지기 전에는 아래 "테스트 기준"을 따릅니다.

| 항목 | 어긋난 내용 | 테스트 기준 |
| --- | --- | --- |
| PLC가 PC 끊김을 판단하는 시간 | PIF-05와 PRD 9.4는 1초, PLC-07은 500 ms | 1초 |
| 같은 알람 반복 | PMC 명세 4.2는 활성 중이면 횟수만 증가, ALM-01은 1초 안의 반복만 묶음 | PMC 명세 |
| 알람 등급 | PMC 명세는 3개(ALARM, WARNING, INFO), ALM-01은 Fault까지 4개 | PMC는 3개, CTC는 4개 |
| 하드 인터락 위치 | PLC-01은 스캔의 첫 작업, PLC-03은 출력 직전 | 출력 직전 |
| 하드 인터락 개수 | PLC-03은 15개 이상, PMC 명세 5.1에 적힌 것은 6개 | 적힌 6개 (장비별로 풀면 표에 29줄) |
| 레시피 스텝 수 | 로드맵은 9스텝, 스텝 목록은 명세에 없음 | 한 사이클 4스텝 순서만 확인 |
| SEASON, MONITOR에서 펄스가 연속 2회 빠졌을 때 (제안) | PMC 명세 2.1은 이때 나가는 길이 없고, 4.3의 FDC-MP-01 자동 조치는 DISABLE | 4.3. 바로 DISABLED로 가고 정비를 처음부터 다시 함 |
