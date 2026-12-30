# 아키텍처

ALDex는 장비 SW를 주기와 역할에 따라 여섯 층으로 나눕니다. 아래층일수록 빠르고 단순하며, 위층일수록 판단이 많습니다.

이 문서는 **목표 구성**입니다. 지금 구현된 범위는 [README의 현재 상태](../README.md#-현재-상태)에 있습니다.

## 계층

| 층 | 이름 | 언어 | 주기 | 하는 일 |
| --- | --- | --- | --- | --- |
| 6 | Host, MES | Python, Spring Boot | 이벤트 | 작업 지시, 이벤트와 알람 수신, 결과 저장 |
| 5 | MMI | C# Avalonia | 100 ms | 화면, 조작, 트렌드 |
| 4 | CTC | C# .NET 8 | 10~100 ms | 잡, 스케줄러, 알람 집계, SECS/GEM |
| 3 | PMC ×3, TMC | C++20 | 10 ms | 공정 상태 머신, 레시피 실행, FDC, 로봇 반송 |
| 2 | Soft PLC | C++20 | 1 ms | IO 스캔, 하드 인터락, ALD 펄스 실행 |
| 1 | Virtual Plant | C++20 | 0.1 ms | 열, 압력, 유량, 밸브 물리 모델 |

## 프로세스와 통신

```mermaid
flowchart TB
  subgraph EDGE["장비 PC"]
    MMI["MMI"] <-- "TCP, JSON" --> CTC["CTC"]
    CTC <-- "명령과 상태, TCP 바이너리" --> MOD["Module 프로세스<br/>PMC x3, TMC"]
    MOD <-- "PLC 드라이버" --> PLC["Soft PLC"]
    PLC <-- "IO 이미지, 공유 메모리" --> VP["Virtual Plant"]
  end
  subgraph FAB["팹 플랫폼 (K3s)"]
    HOST["host-sim"] --> MES["MES"]
    MES --> DB[("PostgreSQL")]
    MQTT["Mosquitto"] --> FDC["FDC 서비스"]
  end
  CTC -- "HSMS, SECS-II (장비가 먼저 연결)" --> HOST
  MOD -- "센서 트레이스" --> MQTT
```

- 지금은 Soft PLC와 Virtual Plant가 Module 프로세스 안에서 함께 돕니다. 로드맵이 W9까지 SimDriver로 연결하도록 정했기 때문입니다. PMC는 `IPlcDriver`만 쓰므로 프로세스를 나눌 때 제어 코드는 그대로입니다.
- 메시지 형식은 [프로그램 사이의 통신](protocols.md)에 있습니다.
- 장비 SW는 장비 PC에서 직접 실행하고, K3s에는 팹 쪽 시스템만 올립니다. 이유는 [ADR-002](adr/ADR-002-edge-vs-platform.md)에 있습니다.
- PMC는 태그 이름만 압니다. 주소와 프로토콜은 드라이버가 맡으므로, 뒤에 물리 모델이 있든 실제 장치가 있든 제어 코드가 같습니다. 이유는 [ADR-001](adr/ADR-001-layers.md)에 있습니다.

## 지켜야 할 경계

- **빠른 일은 아래층이 합니다.** 수십 ms짜리 밸브 펄스는 PMC가 스텝 테이블을 내려보내고 PLC가 스캔 안에서 실행합니다. CTC는 GC와 OS 스케줄링 때문에 ms 단위를 보장하지 못합니다.
- **인터락은 두 번 겁니다.** CTC의 소프트 인터락과 별개로, PLC의 하드 인터락은 상위 명령과 무관하게 출력 직전에 적용됩니다.
- **시뮬레이션은 결정적입니다.** 고정 tick, 시뮬레이션 시간, 고정 시드를 써서 같은 입력이면 같은 결과가 나옵니다. 리플레이가 여기에 기대고 있습니다([ADR-003](adr/ADR-003-blackbox-replay.md)).

## 웨이퍼 흐름

```mermaid
stateDiagram-v2
  [*] --> InCarrier
  InCarrier --> Aligning: ATM 로봇 Pick
  Aligning --> InLoadLockIn: 정렬 완료
  InLoadLockIn --> WaitPM: 펌프다운 완료
  WaitPM --> Processing: VTM Place
  Processing --> Processed: 정상 종료
  Processing --> Aborted: 알람 Abort
  Processed --> InLoadLockOut: VTM Pick, Place
  Aborted --> InLoadLockOut
  InLoadLockOut --> Returned: 벤트 후 원래 슬롯
  Returned --> [*]
```

## ALD 한 사이클

기본 레시피는 아래 네 스텝을 40번 반복합니다.

| 스텝 | 밸브 | 시간 |
| --- | --- | --- |
| 1. 전구체 펄스 | TMA | 50 ms |
| 2. 퍼지 | N2 | 600 ms |
| 3. 반응물 펄스 | H2O | 50 ms |
| 4. 퍼지 | N2 | 1000 ms |

사이클 앞뒤의 승온, 안정화, 배기 시간은 [`PmParams`](../module/pmc/include/aldex/pmc/PMStateMachine.hpp)에 있습니다. 시연용으로 줄인 값이며 실제 장비보다 짧습니다.
