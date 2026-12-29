---
description: 인프라 규칙 (Terraform, K3s, 스크립트)
paths:
  - "infra/**"
  - "services/**"
---

# 인프라

- 장비 SW(PMC, PLC, CTC, MMI)는 클러스터에 올리지 않는다. 올리는 것은 MES, host-sim, MQTT, 관측뿐이다 ([ADR-002](../../docs/adr/ADR-002-edge-vs-platform.md)).
- 켜 두면 계속 돈이 드는 것(NAT, ALB, EIP, RDS, EKS)은 쓰지 않는다. 4시간 자동 정지와 예산 알림을 끄지 않는다.
- 로컬 확인은 k3d로 한다. `terraform apply`, `infra/scripts/up.sh`, `deploy.sh`, `destroy.sh`는 경수 님이 하라고 할 때만 실행한다.
- 비밀값은 예시 파일(`*.example`)에 이름만 적는다.
- 고친 뒤 `terraform validate`, `kustomize build`, `shellcheck` 중 해당하는 것을 돌린다.
