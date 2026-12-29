output "instance_id" {
  value = aws_instance.k3s.id
}

output "public_ip" {
  description = "Changes on every start because there is no Elastic IP"
  value       = aws_instance.k3s.public_ip
}

output "base_domain" {
  description = "Free wildcard DNS: mes.<ip>.sslip.io resolves to the instance"
  value       = "${aws_instance.k3s.public_ip}.sslip.io"
}
