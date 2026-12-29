# ALDex

[![ci](https://github.com/lingard1234/aldex/actions/workflows/ci.yml/badge.svg?branch=dev)](https://github.com/lingard1234/aldex/actions/workflows/ci.yml)

가상 ALD(원자층 증착) 클러스터 장비의 제어 소프트웨어입니다.
웨이퍼를 옮기고, 챔버에서 공정을 실행하고, 이상이 생기면 멈추고 원인을 남기는 흐름을 실제 장비와 같은 계층으로 구현합니다.

*Control software for a simulated ALD cluster tool: soft PLC and process module control in C++20, cluster control and HMI in C#, plus SECS/GEM host, MES and FDC on the fab side.*

> [!NOTE]
> 개발 초기입니다. 화면에서 보낸 명령이 PM(공정 챔버) 한 대까지 갔다가 상태로 돌아오는 뼈대가 실행됩니다. 물리 모델은 임시이고 인터락과 웨이퍼 반송이 없어, 아직 공정을 돌릴 수 없습니다. 자세한 내용은 [현재 상태](#현재-상태)에 있습니다.

## 무엇을 만드나

대상 장비는 EFEM, 로드락 2개, 진공 이송 모듈(VTM), 공정 모듈(PM) 3개로 이루어진 클러스터 장비입니다. 하드웨어 대신 물리 모델(Virtual Plant)을 연결합니다.

- **계층 제어:** 1 ms 주기의 Soft PLC, 10 ms 주기의 모듈 제어, 그 위의 클러스터 제어로 나눕니다.
- **두 번 막는 인터락:** 상위 제어의 소프트 인터락이 뚫려도 PLC의 하드 인터락이 막습니다.
- **블랙박스와 리플레이:** 알람 직전의 신호를 남기고, 그 기록을 다시 입력해 같은 알람을 재현합니다.
- **팹 연동:** SECS/GEM으로 호스트와 통신하고 결과를 MES에 보고합니다.

계층과 데이터 흐름은 [아키텍처 문서](docs/architecture.md)에 있습니다.

## 바로 실행하기

CMake 3.24 이상, C++20 컴파일러, Make가 필요합니다. 첫 빌드 때 GoogleTest를 내려받습니다.

```bash
git clone https://github.com/lingard1234/aldex.git
cd aldex
make test
```

전체를 실행하려면 .NET SDK 8도 필요합니다. PM1의 상태가 보이는 창이 뜹니다.

```bash
make demo
```

아직 구현하지 않은 인수 시험은 `Skipped`로 표시됩니다. C# 테스트와 새니타이저 빌드는 [개발 가이드](docs/development.md)를 보세요.

## 현재 상태

| 구성 요소 | 경로 | 언어 | 상태 | 계획 |
| --- | --- | --- | --- | --- |
| 공통 (블랙박스 링 버퍼, IO 맵, PLC 드라이버) | [`common/`](common) | C++20 | 구현 (드라이버는 SimDriver만) | W1~W2 |
| PM 상태 머신 | [`module/pmc/`](module/pmc) | C++20 | 구현 | W1 |
| 레시피 실행, FDC, 알람 | `module/pmc/` | C++20 | 예정 | W2~W4 |
| Virtual Plant, Soft PLC | [`field/`](field) | C++20 | 뼈대 (임시 모델, 인터락 없음) | W2~W3 |
| Module 프로세스 | [`module/app/`](module/app), [`module/ipc/`](module/ipc) | C++20 | 뼈대 (PM1만) | W5 |
| 클러스터 제어 (CTC) | [`ctc/`](ctc) | C# .NET 8 | 뼈대 (명령과 상태 전달) | W5 |
| 장비 화면 (MMI) | [`mmi/`](mmi) | C# Avalonia | 뼈대 (PM1 창 하나), 목표는 [HTML 프로토타입](prototype/mmi-v6.html) | W6 |
| SECS/GEM 호스트, MES | [`services/`](services) | Python, Spring Boot | 예정 | W7 |
| 팹 플랫폼 | [`infra/`](infra) | Terraform, Kustomize | 정적 검사만 통과, 실제 기동 전 | W7~W8 |

- 상태 머신은 상태 14개의 명령 허용표, 최소 시간, 타임아웃, 알람 전이를 다룹니다. 온도, 압력, 사이클 수는 아직 테스트가 넣어 주는 값입니다.
- 인수 시험 TC-01~14는 등록만 되어 있고, 기능이 들어갈 때마다 하나씩 켭니다.
- W1은 2026-12-28에 시작하는 주입니다. 진행 상황은 [마일스톤](https://github.com/lingard1234/aldex/milestones)에서 볼 수 있습니다.

## 문서

- [문서 목록](docs/README.md)
- [아키텍처](docs/architecture.md)
- [개발 가이드](docs/development.md)
- [설계 결정 기록(ADR)](docs/adr/README.md)
- [팹 플랫폼 인프라](infra/README.md)

## 기여

이슈와 PR 규칙은 [CONTRIBUTING.md](CONTRIBUTING.md)에 있습니다.
