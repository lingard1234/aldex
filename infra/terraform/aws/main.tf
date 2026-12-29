# ALDex fab-side platform on a single EC2 instance running K3s.
# Cost rules baked in:
#   - default VPC only (no NAT gateway, no ALB, no EKS, no RDS)
#   - one ARM instance, auto-stops itself after MAX_UPTIME_HOURS
#   - no Elastic IP (an EIP is billed even while the instance is stopped)
#   - optional spot pricing
#   - monthly budget alert by email

terraform {
  required_version = ">= 1.6"
  required_providers {
    aws = {
      source  = "hashicorp/aws"
      version = "~> 5.0"
    }
  }
}

provider "aws" {
  region = var.region
  default_tags {
    tags = {
      Project = "aldex"
      Owner   = var.owner
    }
  }
}

data "aws_vpc" "default" {
  default = true
}

data "aws_subnets" "default" {
  filter {
    name   = "vpc-id"
    values = [data.aws_vpc.default.id]
  }
}

# Latest Amazon Linux 2023 ARM64 AMI (resolved at plan time, no hard-coded ID)
data "aws_ssm_parameter" "al2023_arm" {
  name = "/aws/service/ami-amazon-linux-latest/al2023-ami-kernel-default-arm64"
}

resource "aws_key_pair" "this" {
  key_name   = "aldex-${var.owner}"
  public_key = file(var.ssh_public_key_path)
}

resource "aws_security_group" "aldex" {
  name        = "aldex-platform"
  description = "ALDex K3s platform: only my IP can reach it"
  vpc_id      = data.aws_vpc.default.id

  dynamic "ingress" {
    for_each = {
      ssh   = 22
      https = 443
      http  = 80   # Let's Encrypt HTTP-01 challenge
      k8s   = 6443 # kubectl from my laptop
      mqtt  = 1883 # equipment trace data (Interface A stand-in)
      hsms  = 5000 # SECS/GEM HSMS, equipment connects in ACTIVE mode
    }
    content {
      description = ingress.key
      from_port   = ingress.value
      to_port     = ingress.value
      protocol    = "tcp"
      cidr_blocks = ingress.key == "http" ? ["0.0.0.0/0"] : [var.allowed_cidr]
    }
  }

  egress {
    from_port   = 0
    to_port     = 0
    protocol    = "-1"
    cidr_blocks = ["0.0.0.0/0"]
  }
}

resource "aws_instance" "k3s" {
  ami                         = data.aws_ssm_parameter.al2023_arm.value
  instance_type               = var.instance_type
  subnet_id                   = data.aws_subnets.default.ids[0]
  vpc_security_group_ids      = [aws_security_group.aldex.id]
  key_name                    = aws_key_pair.this.key_name
  associate_public_ip_address = true # billed per hour only while running

  # "shutdown -h" from inside the instance stops it (keeps the disk, stops compute billing)
  instance_initiated_shutdown_behavior = "stop"

  dynamic "instance_market_options" {
    for_each = var.use_spot ? [1] : []
    content {
      market_type = "spot"
      spot_options {
        spot_instance_type             = "persistent"
        instance_interruption_behavior = "stop"
      }
    }
  }

  root_block_device {
    volume_type           = "gp3"
    volume_size           = var.disk_gb
    delete_on_termination = true
    encrypted             = true
  }

  metadata_options {
    http_tokens = "required" # IMDSv2 only
  }

  user_data = templatefile("${path.module}/cloud-init.sh.tftpl", {
    max_uptime_hours = var.max_uptime_hours
    k3s_version      = var.k3s_version
  })

  # The AMI lookup returns a newer image every few weeks. Without this, the next up.sh would
  # replace the instance and delete its disk (MES data). Run destroy.sh to move to a new AMI.
  lifecycle {
    ignore_changes = [ami]
  }

  tags = {
    Name = "aldex-k3s"
  }
}

# Email alert when month-to-date spend crosses 50 / 80 / 100 % of the budget
resource "aws_budgets_budget" "monthly" {
  name         = "aldex-monthly"
  budget_type  = "COST"
  limit_amount = var.monthly_budget_usd
  limit_unit   = "USD"
  time_unit    = "MONTHLY"

  dynamic "notification" {
    for_each = [50, 80, 100]
    content {
      comparison_operator        = "GREATER_THAN"
      threshold                  = notification.value
      threshold_type             = "PERCENTAGE"
      notification_type          = "ACTUAL"
      subscriber_email_addresses = [var.alert_email]
    }
  }
}
