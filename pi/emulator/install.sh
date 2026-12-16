#!/bin/bash
# Installs the FairSeas emulator as a service on the Pi (copied to ~/fairseas-emulator by the laptop).
set -e
sudo tee /etc/systemd/system/fairseas-emulator.service >/dev/null <<'EOF'
[Unit]
Description=FairSeas boat emulator (simulated instruments + autopilot into Signal K)
After=signalk.service
Wants=signalk.service

[Service]
User=pi
WorkingDirectory=/home/pi/fairseas-emulator
ExecStart=/usr/bin/node /home/pi/fairseas-emulator/emulator.js
Restart=always
RestartSec=5
Environment=NODE_OPTIONS=--max-old-space-size=48

[Install]
WantedBy=multi-user.target
EOF
sudo systemctl daemon-reload
sudo systemctl enable fairseas-emulator
sudo systemctl restart fairseas-emulator
sleep 3
systemctl is-active fairseas-emulator
curl -s http://localhost:3010/status; echo
