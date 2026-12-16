#!/bin/bash
# FairSeas: Signal K health check (11 Dec 2026, pending-changes.md item 76). Run every minute by signalk-health.timer.
# Asks Signal K's own web API on this Pi. If it doesn't answer 3 times in a row (about 3 min) while the service is
# running, Signal K is hung (not crashed: a crash is already handled by Restart=always) -> restart it and log it.
# Does nothing while Signal K is stopped, or in its first 3 minutes after a start. Logs to the journal as
# "signalk-health" (journalctl -t signalk-health).
URL=http://127.0.0.1:3000/signalk
FAILS=/run/signalk-health.fails
LIMIT=3
GRACE=180   # seconds after a (re)start before checking

systemctl is-active --quiet signalk || { rm -f "$FAILS"; exit 0; }
since=$(systemctl show signalk -p ActiveEnterTimestampMonotonic --value)
now=$(awk '{print int($1 * 1000000)}' /proc/uptime)
if [ -n "$since" ] && [ "$since" -gt 0 ] && [ $(( (now - since) / 1000000 )) -lt $GRACE ]; then rm -f "$FAILS"; exit 0; fi

if curl -fsS -m 15 -o /dev/null "$URL"; then
  [ -f "$FAILS" ] && logger -t signalk-health "Signal K answers again after $(cat "$FAILS") failed check(s)"
  rm -f "$FAILS"; exit 0
fi
n=$(( $(cat "$FAILS" 2>/dev/null || echo 0) + 1 )); echo "$n" > "$FAILS"
logger -t signalk-health "Signal K did not answer ($n of $LIMIT)"
if [ "$n" -ge "$LIMIT" ]; then
  logger -t signalk-health "Signal K hung: restarting it"
  rm -f "$FAILS"
  systemctl restart signalk
fi
