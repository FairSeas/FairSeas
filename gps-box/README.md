# FairSeas GPS box

A NodeMCU (ESP8266) with a REYAX RYS352A GPS, a BMI160 motion sensor and a QMC5883P compass. It sends the GPS sentences to
Signal K over Wi-Fi as a backup position source, and gives heading, heel and pitch to the `fairseas-gnss` plugin.

Wiring and setup are described at the top of `fairseas-gps/fairseas-gps.ino`. The compass has to be calibrated after the
box is mounted.

With no network saved, the box opens its own Wi-Fi, `FairSeas-GPS-setup`, where you choose the boat's network. That setup
network has no password and is open only during setup.
