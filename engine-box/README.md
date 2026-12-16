# FairSeas engine box

An ESP32 DevKit that measures engine-room temperature and humidity (DHT22), motion (PIR), engine vibration (MPU-6050) and
up to eight temperature probes (DS18B20). It sends the readings over Wi-Fi; the `fairseas-sensors` plugin puts them into
Signal K.

- `fairseas-sensor/`: the firmware. Wiring and message formats are described at the top of `fairseas-sensor.ino`.
- `sensor-bench-test/`: a small sketch for testing the sensors on the bench.

With no network saved, the box opens its own Wi-Fi, `FairSeas-Sensor-setup`, where you choose the boat's network. That
setup network has no password and is open only during setup.
