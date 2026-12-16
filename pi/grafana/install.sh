#!/bin/bash
# Installs the FairSeas dashboards into Grafana via file provisioning (folder "FairSeas").
# Run on the Pi from the folder holding build-dashboards.js:  bash install.sh
set -e
DIR=/var/lib/grafana/dashboards/FairSeas
sudo mkdir -p "$DIR"
TMP=$(mktemp -d)
node "$(dirname "$0")/build-dashboards.js" "$TMP"
sudo cp "$TMP"/*.json "$DIR"/
sudo chown -R grafana:grafana /var/lib/grafana/dashboards
rm -rf "$TMP"
sudo tee /etc/grafana/provisioning/dashboards/FairSeas.yaml >/dev/null <<'EOF'
apiVersion: 1
providers:
  - name: FairSeas
    folder: FairSeas
    type: file
    allowUiUpdates: true
    updateIntervalSeconds: 60
    options:
      path: /var/lib/grafana/dashboards/FairSeas
EOF
sudo systemctl restart grafana-server
sleep 25
systemctl is-active grafana-server
sudo journalctl -u grafana-server --since "-1min" --no-pager | grep -i -E "provision|dashboard" | grep -i -E "error|fail|warn" | tail -5 || true
