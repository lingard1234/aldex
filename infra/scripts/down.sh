#!/usr/bin/env bash
# Stop the instance. Compute and public IPv4 billing stop; only the disk is billed.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
ID=$(terraform -chdir="$ROOT/terraform/aws" output -raw instance_id)
aws ec2 stop-instances --instance-ids "$ID" >/dev/null
aws ec2 wait instance-stopped --instance-ids "$ID"
echo "Stopped $ID. Run scripts/destroy.sh to remove the disk too."
