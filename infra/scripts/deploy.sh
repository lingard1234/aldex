#!/usr/bin/env bash
# Render an overlay, fill in the host name, apply. Usage: scripts/deploy.sh local|aws|aws-obs
set -euo pipefail
OVERLAY="${1:?local|aws|aws-obs}"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
if [ "$OVERLAY" = local ]; then
  DOMAIN=localhost
  WEB=http PORT=:8080 # k3d-local.yaml maps 8080 to Traefik, no TLS
else
  WEB=https PORT=
  export KUBECONFIG="$ROOT/kubeconfig.aws"
  DOMAIN="$(terraform -chdir="$ROOT/terraform/aws" output -raw base_domain)"
  : "${ACME_EMAIL:?set ACME_EMAIL for TLS certificates}"
  sed "s/ACME_EMAIL_PLACEHOLDER/$ACME_EMAIL/" "$ROOT/deploy/cluster/traefik-acme.yaml" | kubectl apply -f -
fi
kubectl kustomize "$ROOT/deploy/overlays/$OVERLAY" | sed "s/HOST_PLACEHOLDER/$DOMAIN/g" | kubectl apply -f -
kubectl -n aldex rollout status deploy/mes --timeout=300s || true
echo "MES:     $WEB://mes.$DOMAIN$PORT"
[ "$OVERLAY" != aws ] && echo "Grafana: $WEB://grafana.$DOMAIN$PORT"
echo "MQTT:    $DOMAIN:1883   HSMS host: $DOMAIN:5000 (equipment connects in ACTIVE mode)"
