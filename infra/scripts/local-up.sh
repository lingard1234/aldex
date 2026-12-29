#!/usr/bin/env bash
# Laptop cluster. Cost: 0.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
k3d cluster list aldex >/dev/null 2>&1 || k3d cluster create --config "$ROOT/deploy/cluster/k3d-local.yaml"
"$ROOT/scripts/deploy.sh" local
