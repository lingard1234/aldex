# ALDex

가상 ALD 클러스터 장비(EFEM · LL ×2 · VTM · PM ×3)의 제어 소프트웨어.
Soft PLC부터 PMC·CTC·MMI, SECS/GEM 호스트, MES, FDC까지 장비가 공정을 실행하고 이상에 대응하는 흐름 전체를 구현한다.

> 기획·명세는 노션 "ALD 클러스터 장비 컨트롤러 · 기획" (PRD, 시스템 아키텍처, PMC 상태 머신 명세서, 로드맵 · 5월 기능 완료).

## 구조

| 경로 | 언어 | 내용 | 로드맵 |
| --- | --- | --- | --- |
| `common/` | C++20 | 공통 (BlackBox 링 버퍼) | W1 |
| `module/pmc/` | C++20 | PM 상태 머신, 레시피 실행, FDC, 알람 | W1~W4 |
| `field/` | C++20 | Soft PLC, Virtual Plant | W2~W3 |
| `ctc/` | C# .NET 8 | 잡·스케줄러·알람 집계 | W5 |
| `mmi/` | C# Avalonia | 장비 화면 | W6 |
| `host/`, `services/` | Python / Spring Boot | SECS/GEM 호스트, MES | W7 |
| `infra/` | Terraform · Kustomize | EC2 + K3s 팹 플랫폼 (비용 최소) | W7~W8 |
| `prototype/mmi-v6.html` | HTML | 운전 규칙을 검증한 MMI 프로토타입 | 완료 |
| `docs/adr/` | - | 설계 결정 기록 | - |

## 빌드

```bash
make test     # C++ 빌드 + GoogleTest
make asan     # AddressSanitizer + UBSan
make ctc      # C# 테스트 (dotnet 8 필요)
make format   # 코드 스타일 맞추기 (clang-format 18)
make lint     # clang-format, clang-tidy 검사 (CI와 같음)
```

## 현재 상태 (W1)

- PM 명령 × 상태 허용표 (명세서 2.3) 구현, 단위 테스트 10개
- PM 상태 14개의 최소 시간·타임아웃·알람 전이와 상태별 출력 (명세서 2.1) 구현, 단위 테스트 16개. 온도·압력·사이클 수는 아직 테스트가 넣어 주는 값이고, W2~W4에 플랜트·RecipeExecutor·FdcMonitor가 채운다
- BlackBox 링 버퍼 + 테스트 3개
- 인수 시험 TC-01~14는 skip 상태로 등록. 기능이 들어갈 때마다 켠다
