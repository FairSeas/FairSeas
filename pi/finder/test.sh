#!/bin/bash
# Test on a separate network inside the Pi (namespaces): nothing is sent on the boat's Wi-Fi. sudo bash test.sh
# "pi" and two devices on a switch that drops every message to all devices, as the router does.
cd "$(dirname "$0")"; T=$(mktemp -d); bad=0; n=0
ck(){ n=$((n+1)); if [ "$1" = 0 ]; then echo "ok    $2"; else bad=$((bad+1)); echo "FAIL  $2"; fi; }
clean(){ kill $F $L $C 2>/dev/null; for x in fpi fd1 fd2 fsw; do ip netns del $x 2>/dev/null; done; rm -rf "$T"; }; trap clean EXIT
ip netns add fsw; ip -n fsw link add br0 type bridge; ip -n fsw link set br0 up
i=1; for x in fpi fd1 fd2; do ip netns add $x; ip link add w0 netns $x type veth peer name p$i netns fsw; ip -n fsw link set p$i master br0 up
  ip -n $x link set lo up; ip -n $x link set w0 address 02:00:00:00:00:0$i up; ip -n $x addr add 10.99.0.$i/24 dev w0; i=$((i+1)); done
block(){ for k in 1 2 3; do ip netns exec fsw tc qdisc add dev p$k clsact; ip netns exec fsw tc filter add dev p$k ingress flower dst_mac 01:00:00:00:00:00/01:00:00:00:00:00 action drop; done; }
flush(){ ip -n $1 neigh flush all; }
P(){ ip netns exec $1 ping -c 1 -W 1 $2 >/dev/null 2>&1; }
sleep 1; P fd1 10.99.0.1; ck $? "test network works before blocking"
block; flush fpi; flush fd1; flush fd2; P fd1 10.99.0.1; ck $((! $?)) "blocked: the device can't find the Pi (today's fault)"
P fpi 10.99.0.2; ck $((! $?)) "blocked: the Pi can't find the device"
cat > $T/c.json <<J
{"interface":"w0","everySeconds":3,"searchSeconds":4,"signalkPort":3999,"hostname":"boatpi","devices":[{"name":"D1","ip":"10.99.0.2","mac":"02:00:00:00:00:02","display":true},{"name":"D2","ip":"10.99.0.3","mac":"02:00:00:00:00:03"},{"name":"D3","ip":"10.99.0.77"}]}
J
mkdir $T/s $T/r; start(){ STATE_DIRECTORY=$T/s RUNTIME_DIRECTORY=$T/r ip netns exec fpi python3 -I "$PWD/fairseas-finder.py" $T/c.json >> $T/log 2>&1 & F=$!; }
start; sleep 6; flush fpi
sleep 4; P fd1 10.99.0.1; ck $? "device 1 finds the Pi"; P fd2 10.99.0.1; ck $? "device 2 finds the Pi"; P fpi 10.99.0.2; ck $? "the Pi finds device 1"
flush fd1; sleep 4; P fd1 10.99.0.1; ck $? "device restarted: finds the Pi again"
kill $F; flush fpi; flush fd1; start; sleep 5; P fd1 10.99.0.1; ck $? "Pi restarted: found again"
cat > $T/m.py <<'M'
import socket,sys,time
s=socket.socket(socket.AF_INET,socket.SOCK_DGRAM);s.bind(('10.99.0.2',5353));s.settimeout(.2);n=0;ok=True;t=time.time()
while time.time()-t<float(sys.argv[1]):
  try:d,a=s.recvfrom(500)
  except TimeoutError:continue
  n+=1;ok=ok and a==('10.99.0.1',5353) and d[12:26]==b'\x06boatpi\x05local\x00' and d[-4:]==socket.inet_aton('10.99.0.1')
print(n if ok else 'wrong')
M
r=$(ip netns exec fd1 python3 $T/m.py 2); [ "$r" = 0 ]; ck $? "Signal K not running: no names sent ($r)"
ip netns exec fpi python3 -c "
import socket,time
s=socket.create_server(('10.99.0.1',3999));k=[]
while 1:k.append(s.accept())" & L=$!
sleep 1; r=$(ip netns exec fd1 python3 $T/m.py 3); [ "$r" != wrong ] && [ "$r" -ge 4 ] && [ "$r" -le 8 ]; ck $? "display not connected: gets the Pi's name, correct ($r in 3 s)"
ip netns exec fd1 python3 -c "
import socket,time
s=socket.create_connection(('10.99.0.1',3999));time.sleep(60)" & C=$!
sleep 1.5; r=$(ip netns exec fd1 python3 $T/m.py 2); [ "$r" = 0 ]; ck $? "display connected: names stop ($r)"
ip -n fd2 addr flush dev w0; ip -n fd2 addr add 10.99.0.203/24 dev w0; sleep 26; grep -q "D2: now at 10.99.0.203" $T/log; ck $? "new address from the router: found"
P fd2 10.99.0.1; ck $? "and it finds the Pi from there"; grep -q 10.99.0.203 $T/s/learned.json; ck $? "new address kept"
ip -n fpi link set w0 down; sleep 4; ip -n fpi link set w0 up; sleep 8; kill -0 $F; ck $? "Wi-Fi away and back: still running"; flush fd1; sleep 4; P fd1 10.99.0.1; ck $? "and helping again"
! grep -q Traceback $T/log; ck $? "no errors in the log"; python3 -c "import json;s=json.load(open('$T/r/state.json'));assert len(s['devices'])==3"; ck $? "state file can be read"
echo "cpu: $(ps -o cputimes=,etimes=,rss= -p $F | awk '{print $1" s in "$2" s, memory "$3/1024" MB"}')"; cat $T/log | sort | uniq -c | head -20
echo "$n checks, $bad failed"
