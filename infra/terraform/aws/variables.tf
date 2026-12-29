variable "region" {
  description = "AWS region. Seoul keeps HSMS latency low from Korea."
  type        = string
  default     = "ap-northeast-2"
}

variable "owner" {
  description = "Tag and key-pair suffix"
  type        = string
  default     = "kyungsoo"
}

variable "instance_type" {
  description = "t4g.small (2 GB) runs the core profile. t4g.medium (4 GB) runs core + observability."
  type        = string
  default     = "t4g.small"
}

variable "use_spot" {
  description = "Spot is cheaper but AWS can stop it any time. Keep false before a live demo."
  type        = bool
  default     = false
}

variable "disk_gb" {
  description = "Root disk. The disk is the only thing billed while the instance is stopped."
  type        = number
  default     = 20
}

variable "max_uptime_hours" {
  description = "The instance shuts itself down after this many hours of uptime."
  type        = number
  default     = 4
}

variable "k3s_version" {
  description = "Pinned K3s release so rebuilds are reproducible"
  type        = string
  default     = "v1.31.4+k3s1"
}

variable "allowed_cidr" {
  description = "Your public IP in CIDR form, e.g. 203.0.113.7/32 (scripts/up.sh fills this in)"
  type        = string
}

variable "ssh_public_key_path" {
  type    = string
  default = "~/.ssh/id_ed25519.pub"
}

variable "monthly_budget_usd" {
  type    = string
  default = "5"
}

variable "alert_email" {
  type = string
}
