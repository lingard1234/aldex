#!/usr/bin/env bash
# Remove everything (instance, disk, security group). Keeps the budget alert.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
TF="$ROOT/terraform/aws"
read -r -p "Delete the instance and its disk (MES data is lost)? [y/N] " ok
[ "$ok" = y ] || exit 1
terraform -chdir="$TF" destroy -auto-approve -target=aws_instance.k3s -target=aws_security_group.aldex -target=aws_key_pair.this -var "allowed_cidr=0.0.0.0/32"
