# 기능 ID 지도

ID로 코드 위치와 시기를 찾는 표다. 내용과 상태는 노션 [기능명세서](https://app.notion.com/p/43da151fdd4c81109999ef97750501ee)가 원본이고, 여기에 없는 ID는 노션에서 찾는다.
노션 커넥터로는 데이터 소스 `collection://43da151f-dd4c-81d4-8d87-000bcc48b09a`에서 `"기능 ID" = 'PIF-01'`로 조회한다.

괄호가 없으면 P0이다. 아직 없는 폴더는 예정 위치다.

| 코드 위치 | 주차 | 기능 |
| --- | --- | --- |
| `field/plant/` | W2 | PLT-01 열 모델, PLT-02 압력·유량·밸브 모델, PLT-03 로봇·로드락 모델, PLT-04 시간 모드, PLT-05 노이즈·드리프트(P1), PLT-06 고장 주입 |
| `field/plc/` | W3 | PLC-01 1 ms 스캔, PLC-02 펑션 블록, PLC-03 하드 인터락, PLC-04 ALD 펄스 스텝 테이블, PLC-07 워치독(P1), PLC-ST-01 ST 스타일 함수 블록 |
| `field/plc/` | W3 (제안) | PLC-05 PID. 단순 P 제어를 기준선으로 먼저 잰다 |
| `field/plc/` | W9 | PLC-06 Modbus TCP 서버 |
| `common/`, `module/pmc/` (TagService) | W2 | PIF-01 IO 맵 로더, PIF-02 드라이버 인터페이스와 SimDriver |
| `common/`, `module/pmc/` (TagService) | W3, W4 | PIF-03 블록 폴링·IO 캐시, PIF-04 명령 핸드셰이크, PIF-05 하트비트·재연결 |
| `common/` | W9, W10 | PIF-06 MC 3E, PIF-07 Modbus RTU(P1), PIF-08 ADS(P2, 보류) |
| `common/`, `field/plc/` | W3, W4 | BBX-01 블랙박스 덤프, BBX-02 first-out 원인 후보, BBX-04 원인 보고서, IPC-01 공유 메모리와 소켓 |
| 리플레이 도구 | W8 | BBX-03 장애 로그 리플레이(P1) |
| `module/pmc/` | W1~W4 | PMC-01 레시피 변환, PMC-02 스텝 시퀀서. FdcMonitor, AlarmManager, MaintenanceManager는 PMC 명세서 4, 6, 7장 |
| `module/pmc/` | W10, W11 | PMC-03 온도 제어·자동 튜닝, PMC-04 압력·유량 제어, PMC-05 밸브 지연 보정(P1) |
| `module/tmc/` | W5 | TMC-02 Pick·Place, TMC-03 로드락 펌프·벤트, TMC-04 티칭·얼라이너(P1) |
| `module/tmc/` | W11 | TMC-01 S커브 모션 |
| `ctc/` | W5 | JOB-01 캐리어 맵핑, JOB-02 잡 제어, SCH-01 스케줄러 틀, SCH-02 데드락 방지, ALM-01 알람 관리, ALM-02 편차 감시, ALM-03 소프트 인터락, SYS-02 프로세스 통신·실행 |
| `ctc/` | W12 이후 | SCH-03 Q-time, SCH-04 로드락 교대, SCH-05 챔버 고장 재배분(P1), SCH-06 벤치 하네스, RCP-01 3단 레시피, RCP-02 막두께 보정(P2), SYS-01 권한(P1) |
| `ctc/` | 노션 확인 | DC-01 이벤트 로그·웨이퍼 이력, DC-02 트레이스 요약, DC-03 PM 카운터(P2) |
| `mmi/` | W6 | UI-01 메인, UI-02 모듈 상세·트렌드, UI-04 알람, UI-05 레시피 편집, UI-07 IO·유지보수(P1) |
| `ctc/`, `services/host/` | W7, W16 | GEM-01 HSMS(P1), GEM-02 SECS-II(P1), GEM-03 통신·제어 상태(P1), GEM-04 이벤트·원격 명령(P1), GEM-05 알람·레시피(P1), GEM-07 스풀(P1), GEM-08 테스트 호스트(P1), GEM-TR-01 트레이스 뷰어(P2) |
| `services/mes/` | W7 이후 | MES-01 Lot·웨이퍼 추적, MES-02 디스패칭, MES-05 알람·OCAP, MES-03·04·06·07(P1), MES-08 대시보드(P2) |
| 품질 | W13, W14 | FDC-02 SPC 한계, FDC-01 이상 탐지(P2), FDC-03 PCA(P1), FDC-04 탐지 성능(P1), R2R-01 EWMA(P1), DAQ-01 트레이스 수집, VM-01 가상 계측(P2) |
| `infra/` | W7, W8 | INF-01 IaC, INF-02 비용 가드, INF-03 매니페스트, INF-04 GitOps(P1), INF-05 관측(P1), INF-06 장애 시나리오(P1) |
| `.github/`, 공통 | 노션 확인 | CI-01 멀티 언어 빌드, CI-02 시나리오 25잡, CI-03·04(P1), CI-05(P2), SYS-03 실험 리포트, REL-01 릴리스(P1), WIN-01 Windows 빌드(P1), NTF-01 구조화 로그, NTF-02 알림(P1) |
