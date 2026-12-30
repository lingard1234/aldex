# ALDex

[![ci](https://github.com/lingard1234/aldex/actions/workflows/ci.yml/badge.svg?branch=dev)](https://github.com/lingard1234/aldex/actions/workflows/ci.yml)

반도체 공장에서 쓰는 ALD(원자층 증착) 장비를 가상으로 만들고, 그 장비를 움직이는 제어 소프트웨어를 개발하는 프로젝트입니다.

*Control software for a simulated ALD cluster tool: soft PLC and process module control in C++20, cluster control and HMI in C#, plus SECS/GEM host, MES and FDC on the fab side.*

- 📐 [아키텍처](docs/architecture.md): 계층, 프로세스 구성, 통신, 웨이퍼와 레시피 흐름
- 🧭 [설계 결정과 이유(ADR)](docs/adr/README.md): 계층 분리, 장비와 팹 플랫폼 분리, 블랙박스와 리플레이
- 🔌 [프로그램 사이의 통신](docs/protocols.md): Module, CTC, MMI가 주고받는 메시지 형식
- 🧪 [테스트 계획](docs/test-plan.md): 기능별 테스트와 켜는 시기
- 📚 [전체 문서 목록](docs/README.md)

> [!NOTE]
> 개발 초기입니다. 화면에서 보낸 명령이 PM(공정 챔버) 한 대까지 갔다가 상태로 돌아오는 뼈대가 실행됩니다. 물리 모델은 임시이고 인터락과 웨이퍼 반송이 없어, 아직 공정을 돌릴 수 없습니다. 자세한 내용은 [현재 상태](#-현재-상태)에 있습니다.

## 💡 프로젝트 소개

**ALD**는 웨이퍼 표면에 아주 얇은 막을 원자층 단위로 한 겹씩 쌓는 공정입니다. 가스를 넣고 빼는 짧은 과정을 수십 번 반복하므로, 밸브를 정확한 시간에 여닫고 온도와 압력을 지키는 제어가 중요합니다.

실제 장비는 없으므로 온도, 압력, 밸브, 로봇의 움직임을 물리 모델이 대신 계산합니다. 그 위에 제어 프로그램을 실제 장비처럼 계층으로 나눠 올립니다.

| 프로그램 | 하는 일 | 웹 서비스에 비유하면 |
| --- | --- | --- |
| MMI | 사람이 장비 상태를 보고 조작하는 화면 | 프론트엔드 |
| CTC | 웨이퍼 순서를 정하고 장비 전체를 지휘 | 서비스 계층 |
| PMC, TMC | 챔버의 공정 진행(PMC), 로봇의 웨이퍼 반송(TMC) | 도메인 로직 |
| Soft PLC | 1 ms마다 센서를 읽고 밸브를 움직이며, 위험한 출력을 차단 | DB 드라이버와 제약 조건 |
| Virtual Plant | 장비 하드웨어를 대신하는 물리 모델 | 외부 시스템의 Mock 서버 |
| Host, MES | 공장에서 작업을 지시하고 결과를 저장 | 외부 클라이언트와 생산 관리 백엔드 |

웨이퍼는 **EFEM**(투입구) → **로드락**(대기압과 진공 전환) → **VTM**(진공 로봇) → **PM**(증착 챔버) 순서로 들어가고, 공정이 끝나면 되돌아 나옵니다.

이 프로젝트로 구현하려는 것은 세 가지입니다.

- **이중 인터락:** 위험한 명령은 상위 제어(CTC, PMC)가 이유와 함께 거절하고, 그것이 뚫려도 Soft PLC가 출력을 막습니다.
- **블랙박스와 리플레이:** 알람 직전의 신호를 남겨 원인을 찾고, 그 기록을 다시 입력해 같은 알람을 재현합니다.
- **공장 시스템 연동:** 반도체 장비 통신 표준인 SECS/GEM으로 작업 지시를 받고 결과를 MES에 보고합니다.

## 🏗️ 아키텍처

![ALDex 전체 구성도. 장비 PC의 MMI, CTC, Module, Field가 AWS EC2의 K3s에 있는 Host, MES, Mosquitto, FDC, 관측 도구와 연결된다](docs/architecture.png)

목표 구성도입니다. 아직 구현하지 않은 부분도 들어 있습니다.

## 🛠️ Tech Stack

괄호에 주차가 있으면 아직 쓰지 않는 예정 기술입니다. W1은 2026-12-28에 시작하는 주입니다.

### 💻 Language & Framework

| 구분 | 기술 |
| --- | --- |
| PLC, 모듈 제어, 물리 모델 | C++20 |
| 클러스터 제어(CTC) | C# · .NET 8 |
| 장비 화면(MMI) | Avalonia 11.3 |
| MES | Spring Boot (W7 예정) |
| SECS/GEM 호스트 | Python (W7 예정) |
| 빌드 | CMake · Make · .NET SDK |

### 🔌 Communication

| 구간 | 방식 |
| --- | --- |
| MMI ↔ CTC | TCP · JSON |
| CTC ↔ Module | TCP · 길이 프리픽스 바이너리 |
| Module ↔ Soft PLC | SimDriver (MC 3E와 Modbus TCP는 W9 예정) |
| CTC ↔ Host | HSMS · SECS-II (W7 예정) |
| 센서 트레이스 | MQTT · Mosquitto (W14 예정) |

### ☁️ Infrastructure

구성 파일만 있고 실제로 띄워 보지는 않았습니다(W7~W8 예정).

| 구분 | 기술 |
| --- | --- |
| Cloud | AWS EC2 (ARM) |
| Orchestration | K3s · Kustomize |
| IaC | Terraform |
| Database | PostgreSQL 16 |
| Container Registry | GHCR |
| Monitoring | Grafana · VictoriaMetrics · Loki |

### 🧪 Testing & Code Quality

| 구분 | 기술 |
| --- | --- |
| CI | GitHub Actions (바뀐 폴더에 맞는 검사만 실행) |
| C++ 테스트 | GoogleTest · ASan · UBSan |
| C# 테스트 | xUnit |
| 정적 검사와 스타일 | clang-tidy · clang-format · dotnet format |
| 자동 코드 리뷰 | CodeRabbit |

## 🚀 Getting Started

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

## 🚧 현재 상태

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
- 진행 상황은 [마일스톤](https://github.com/lingard1234/aldex/milestones)에서 볼 수 있습니다.

## 🌿 Git Convention

이슈 작성법, 커밋 메시지, 라벨, 릴리스 규칙은 [CONTRIBUTING.md](CONTRIBUTING.md)에 있습니다.

### 1. Branch Strategy

| 브랜치 | 설명 | 분기 기준 | 병합 대상 |
| --- | --- | --- | --- |
| `main` | 마일스톤이 끝난 버전 | - | - |
| `dev` | 개발 기능 통합 | `main` | `main` |
| `feat` | 새로운 기능 개발 | `dev` | `dev` |
| `fix` | 버그 수정 | `dev` | `dev` |
| `refactor` | 기존 코드 리팩터링 | `dev` | `dev` |
| `test` | 테스트 추가와 수정 | `dev` | `dev` |
| `docs` | 문서 작성과 수정 | `dev` | `dev` |
| `style` | 코드 스타일 수정 | `dev` | `dev` |
| `chore` | 빌드, 설정, 기타 변경 | `dev` | `dev` |

브랜치 이름은 `{type}/#{issue-number}-{description}` 형식입니다.

```text
feat/#24-plt-01-heater-model
fix/#2-infra-deploy-bugs
chore/#5-ci-split-by-path
```

- 이슈 폼으로 이슈를 만들면 `dev`에서 브랜치가 자동으로 생깁니다.
- 설명은 영문 소문자와 숫자로 쓰고 단어는 하이픈(`-`)으로 나눕니다.
- `main`과 `dev`에는 직접 push하지 않고 PR로 병합합니다.
- 마일스톤이 끝나면 `dev`를 `main`에 병합합니다.

### 2. Pull Request & Merge Strategy

- PR에 관련 이슈를 연결합니다.
- CI가 통과해야 병합합니다. 승인(Approve)은 필수가 아닙니다.
- **Create a merge commit**으로 병합해 개별 커밋 이력을 남깁니다. Squash와 Rebase 병합은 쓰지 않습니다.
- 병합한 뒤 작업 브랜치를 삭제합니다.

### 3. Code Review

- PR을 열면 CodeRabbit이 한 번 리뷰합니다. 다시 받으려면 PR에 `@coderabbitai review` 댓글을 남깁니다.
- 버그, 인터락, 데이터 정합성에 관한 지적을 먼저 봅니다.
- 모든 제안을 반영할 필요는 없고, 최종 판단은 PR 작성자가 합니다.
