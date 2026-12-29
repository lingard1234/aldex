#!/usr/bin/env bash
# Start (or create) the demo platform. Usage: scripts/up.sh [core|obs]
set -euo pipefail
PROFILE="${1:-core}"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
TF="$ROOT/terraform/aws"
MYIP="$(curl -s https://checkip.amazonaws.com)/32"

TYPE=t4g.small; [ "$PROFILE" = obs ] && TYPE=t4g.medium
terraform -chdir="$TF" init -input=false >/dev/null
terraform -chdir="$TF" apply -auto-approve -var "allowed_cidr=$MYIP" -var "instance_type=$TYPE"

ID=$(terraform -chdir="$TF" output -raw instance_id)
STATE=$(aws ec2 describe-instances --instance-ids "$ID" --query 'Reservations[0].Instances[0].State.Name' --output text)
if [ "$STATE" = stopped ]; then
  echo "Starting stopped instance $ID"
  aws ec2 start-instances --instance-ids "$ID" >/dev/null
fi
aws ec2 wait instance-running --instance-ids "$ID"
terraform -chdir="$TF" refresh -var "allowed_cidr=$MYIP" -var "instance_type=$TYPE" >/dev/null
IP=$(terraform -chdir="$TF" output -raw public_ip)

echo "Waiting for K3s on $IP ..."
until ssh -o StrictHostKeyChecking=accept-new -o ConnectTimeout=5 "ec2-user@$IP" 'sudo test -f /etc/rancher/k3s/k3s.yaml' 2>/dev/null; do sleep 10; done
ssh "ec2-user@$IP" 'sudo cat /etc/rancher/k3s/k3s.yaml' | sed "s/127.0.0.1/$IP/" > "$ROOT/kubeconfig.aws"
# The API certificate was issued for the first public IP. After a stop/start the IP is new, so check
# the certificate against a name that is always in it.
kubectl --kubeconfig "$ROOT/kubeconfig.aws" config set-cluster default --tls-server-name=kubernetes.default >/dev/null
echo "kubeconfig written: export KUBECONFIG=$ROOT/kubeconfig.aws"
echo "Base domain: $IP.sslip.io (changes on every start, no Elastic IP on purpose)"
"$ROOT/scripts/deploy.sh" "aws$( [ "$PROFILE" = obs ] && echo -obs )"
