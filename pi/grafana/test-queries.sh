#!/bin/bash
# Runs every panel query of the provisioned FairSeas dashboards against InfluxDB (last 24 h) and reports rows / errors.
cd /var/lib/grafana/dashboards/FairSeas
node -e '
const fs=require("fs");
for (const f of fs.readdirSync(".").filter(f=>f.endsWith(".json"))) {
  const d=JSON.parse(fs.readFileSync(f));
  d.panels.forEach(p=>(p.targets||[]).forEach(t=>{
    const q=t.query.replace(/v\.timeRangeStart/g,"-24h").replace(/v\.timeRangeStop/g,"now()").replace(/v\.windowPeriod/g,"2m");
    fs.writeFileSync(`/tmp/q_${f.replace(".json","")}_${p.id}${t.refId}.flux`, `// ${d.title} / ${p.title}\n`+q);
  }));
}'
for q in /tmp/q_*.flux; do
  title=$(head -1 "$q" | cut -c4-)
  res=$(influx query -f "$q" --raw 2>&1)
  if echo "$res" | grep -q -i "error"; then echo "ERROR  $title :: $(echo "$res" | grep -i error | head -1 | cut -c1-200)"
  else rows=$(echo "$res" | grep -v '^#' | grep -v '^,result' | grep -c -v '^\s*$'); last=$(echo "$res" | grep -v '^#' | grep -v '^\s*$' | tail -1 | cut -c1-110); echo "ok $rows  $title  | $last"; fi
done
rm -f /tmp/q_*.flux
