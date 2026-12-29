# aldex-infra

ALDex의 **팹 쪽 플랫폼**(MES, SECS/GEM 호스트 시뮬레이터, MQTT 트레이스 수집, 관측)을 띄우는 인프라 코드.
장비 쪽(PMC · Soft PLC · Virtual Plant · CTC · MMI)은 K8s에 올리지 않고 노트북에서 직접 실행한다.
실제 팹에서도 실시간 장비 제어는 장비 PC에서 돌고, K8s는 팹 IT 쪽에서 쓰기 때문이다.

## 1. 구조

```mermaid
flowchart LR
  subgraph EDGE["장비 (노트북, 비용 0)"]
    PLC["Soft PLC 1 ms"] <--> PMC["PMC x3 (C++)"]
    PMC <--> CTC["CTC (C#)"]
    CTC <--> MMI["MMI (Avalonia)"]
    VP["Virtual Plant"] <--> PLC
  end
  subgraph FAB["팹 플랫폼: EC2 1대 + K3s"]
    HOST["host-sim (HSMS PASSIVE :5000)"] --> MES["MES (Spring Boot)"]
    MES --> PG[("PostgreSQL")]
    MQTT["Mosquitto :1883"] --> FDC["FDC 서비스 (P2)"]
    MES --> NTF["Discord / Slack 웹훅"]
    VM["VictoriaMetrics"] -.-> GRAF["Grafana"]
    LOKI["Loki"] -.-> GRAF
  end
  CTC -- "HSMS ACTIVE (장비가 먼저 연결)" --> HOST
  PMC -- "트레이스 10 ms (Interface A 대용)" --> MQTT
  GH["GitHub Actions"] -- "ARM64 이미지" --> GHCR["GHCR"] --> FAB
```

- 장비가 HSMS **ACTIVE** 모드로 클라우드 호스트에 먼저 연결한다. 그래서 집 공유기 포트를 열 필요가 없다.
- 프로필 두 개
  - `core` (t4g.small, 2 GB): MES, PostgreSQL, MQTT, host-sim
  - `obs` (t4g.medium, 4 GB): core + VictoriaMetrics · Loki · Grafana

## 2. 비용을 0에 가깝게 만드는 규칙

| 규칙 | 이유 |
| --- | --- |
| 개발은 전부 로컬 k3d | 클라우드는 시연·통합 테스트 때만 켠다 |
| EC2 한 대, 기본 VPC | NAT 게이트웨이, ALB, EKS 컨트롤 플레인, RDS는 켜져 있는 동안 계속 과금된다. 하나도 안 쓴다 |
| Elastic IP 안 씀 | 공인 IPv4는 시간당 $0.005가 붙고, EIP는 인스턴스를 멈춰도 계속 과금된다. 자동 할당 IP는 인스턴스가 켜져 있을 때만 과금 |
| 4시간 지나면 스스로 종료 | `aldex-autostop.timer`가 10분마다 확인. 끄는 걸 잊어도 최대 4시간치만 나간다 |
| 무료 DNS `sslip.io` | `mes.<IP>.sslip.io`가 그 IP로 풀린다. 도메인 구입 0원 (가비아 도메인은 선택) |
| TLS는 Traefik 내장 ACME | cert-manager 파드 없이 Let's Encrypt 발급 |
| 가벼운 구성 요소 | Prometheus 대신 VictoriaMetrics, 로그 수집 에이전트 없이 앱이 Loki로 직접 전송, JVM은 SerialGC |
| 이미지는 GHCR, CI는 GitHub Actions | 공개 리포면 무료 |
| AWS Budgets $5 알림 | 50 · 80 · 100 %에서 메일 |
| 안 쓰는 기간은 `destroy` | 멈춘 동안에도 디스크(EBS)는 과금된다. 몇 주 안 쓰면 지운다 |

**예상 비용 (추정, 서울 리전)**: 한 달에 시연·통합 테스트 40시간 정도 켜면 인스턴스 + 공인 IP가 1~2달러 수준, 20 GB 디스크를 계속 두면 2달러 안팎이 더 붙는다.
2025년 7월 이후 새로 만든 AWS 계정은 Free 플랜과 크레딧($100, 활동하면 최대 $200)을 받는다. Free 플랜은 유료 전환 전까지 과금되지 않고, 6개월이 지나거나 크레딧을 다 쓰면 끝난다.
정확한 시간당 요금은 인스턴스를 만들기 전에 AWS 요금 페이지에서 확인한다.

## 3. 사용법

```bash
# 로컬 (비용 0)
scripts/local-up.sh                       # k3d 클러스터 + core + obs

# 클라우드
cp terraform/aws/terraform.tfvars.example terraform/aws/terraform.tfvars   # 메일 주소 입력
# deploy/overlays/aws/secrets.example.md 를 보고 시크릿 파일 생성
export ACME_EMAIL=you@example.com
scripts/up.sh core                        # 또는 obs
scripts/cost.sh                           # 이번 달 서비스별 비용
scripts/down.sh                           # 시연 끝나면 정지
scripts/destroy.sh                        # 오래 안 쓸 때 디스크까지 삭제
```

## 4. 디렉터리

```
terraform/aws/     EC2 + 보안그룹(내 IP만) + K3s cloud-init + 자동 종료 + 예산 알림
deploy/base/       MES, PostgreSQL, Mosquitto, host-sim
deploy/components/observability/   VictoriaMetrics, Loki, Grafana
deploy/overlays/   local (k3d) · aws (core) · aws-obs (core + 관측)
deploy/cluster/    k3d 설정, Traefik Let's Encrypt 설정
scripts/           up · deploy · down · destroy · cost · local-up
.github/workflows/ ci가 부르는 infra-check (terraform validate, kustomize + kubeconform), images (ARM64/AMD64 → GHCR)
```

## 5. 시연용 장애 시나리오

| ID | 시나리오 | 기대 결과 |
| --- | --- | --- |
| INF-T1 | 공정 중 `kubectl delete pod -l app=mes` | 장비는 공정 계속, SECS 이벤트 스풀 → MES 복구 후 재전송, 웨이퍼 결과 누락 0 (E7) |
| INF-T2 | host-sim 파드 삭제 | 장비 HSMS 재연결 (T5 · T6 타이머), 통신 상태 MMI 표시 |
| INF-T3 | 인스턴스 재부팅 | K3s · PostgreSQL 데이터 유지, 장비 자동 재연결 |
| INF-T4 | 4시간 경과 | 인스턴스 자동 정지, 다음 `up.sh`에서 새 IP로 복구 |

## 6. 아직 안 된 것

- `services/mes`, `services/host` 소스 (로드맵 W7에서 작성). 이미지 이름은 `ghcr.io/lingard1234/aldex-*`로 잡아 뒀다
- GitOps(Flux)는 W8. Argo CD는 메모리 때문에 t4g.small에 안 맞아서 Flux 사용 예정
- `terraform validate`, 오버레이 3개의 `kustomize build` + kubeconform은 통과한다. 실제 EC2·k3d 기동은 아직 해 보지 않았다
- 저장소가 private이라 GHCR 이미지도 기본값이 private이다. W7 배포 전에 패키지를 공개하거나 `imagePullSecrets`를 넣어야 한다
- `services/*/Dockerfile`이 없어서 `images` 워크플로(태그 `v*`)는 아직 실패한다
- 로컬 `mqtt-passwd.dev`에 계정이 없어서 MQTT 접속이 전부 거절된다. W7에 개발용 계정을 넣는다
