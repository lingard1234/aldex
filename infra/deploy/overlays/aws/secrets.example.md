Create these files next to kustomization.yaml (all are git-ignored):

secrets.db.env
    username=aldex
    password=<long random>

secrets.notify.env
    webhook=<Discord or Slack incoming webhook URL>

mqtt-passwd
    one line from: docker run --rm eclipse-mosquitto:2 sh -c "mosquitto_passwd -c -b /tmp/p equipment <password> && cat /tmp/p"

overlays/aws-obs/secrets.grafana.env
    password=<long random>
