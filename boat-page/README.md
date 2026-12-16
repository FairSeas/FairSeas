# FairSeas boat page

A navigation and monitoring web page for a tablet or laptop on board. It runs on the Raspberry Pi with Node.js on port
3080. Live values come from Signal K, and history comes from InfluxDB.

View only: it sends nothing to Signal K, the displays or the boat network. It has no login, so keep it on the boat's own
network and don't open it to the internet.

Set `DISPLAYS` to the addresses of your displays, and change the InfluxDB bucket name (`BUCKET` in `server.js`) to yours.
