#!/usr/bin/env python3
"""FairSeas finder: helps the displays and boxes find the Pi again.

Before a device can send straight to the Pi it asks every device "who has this address" (ARP), and a display also asks for
the name boatpi.local (mDNS). Some routers and access points hold such messages to every device back, so after a restart a
display stays on "connecting". This helper does the same with messages to one device only, which do get through:
  every 30 s   asks each known device "are you there" (ARP) at its own hardware address. By answering, the device learns
               where the Pi is. If the Pi has lost that device's address, it is put back (only after such an answer).
  every 0.5 s  sends the Pi's name to a display that is there but has no connection to Signal K, until it has one.
  not there    after 3 rounds, and then every 10 minutes, asks the device at every address of the network (a new address from
               the router). While it is off nothing else happens.
Only the devices in config.json get anything, only on the Wi-Fi named there. It changes nothing on the devices.

config.json: {"interface": "wlan0", "devices": [{"name": "Helm", "ip": "192.168.1.51", "mac": "aa:bb:cc:dd:ee:ff", "display": true}]}
  "mac" may be left out: it is learned the first time the Pi hears the device at that address, and kept.
Run: fairseas-finder.py config.json        State for a look: /run/fairseas-finder/state.json
"""
import fcntl, json, os, re, socket, struct, subprocess, sys, time

ETH_IP, ETH_ARP = 0x0800, 0x0806
mac_b = lambda t: bytes.fromhex(t.replace(':', ''))
mac_t = lambda b: b.hex(':')
ip_b, ip_t = socket.inet_aton, socket.inet_ntoa


def good_mac(b): return len(b) == 6 and not b[0] & 1 and any(b)     # one device's address, not a group's


def arp_ask(my_mac, my_ip, mac, ip):
    return mac + my_mac + struct.pack('>HHHBBH', ETH_ARP, 1, ETH_IP, 6, 4, 1) + my_mac + my_ip + b'\0' * 6 + ip


def arp_read(p):                                                      # (sender mac, sender ip, is an answer) or None
    if len(p) < 42 or p[12:20] != struct.pack('>HHHBB', ETH_ARP, 1, ETH_IP, 6, 4): return None
    return p[22:28], p[28:32], p[20:22] == b'\0\2'


def csum(b):
    if len(b) % 2: b += b'\0'
    s = sum(struct.unpack('>%dH' % (len(b) // 2), b))
    while s >> 16: s = (s & 0xffff) + (s >> 16)
    return ~s & 0xffff


def name_frame(my_mac, my_ip, mac, ip, host):                         # mDNS answer "<host>.local is at my_ip", to one device
    q = struct.pack('>6H', 0, 0x8400, 0, 1, 0, 0) + bytes([len(host)]) + host.encode() + b'\5local\0' + struct.pack('>HHIH', 1, 0x8001, 120, 4) + my_ip
    n = 8 + len(q)
    u = csum(my_ip + ip + struct.pack('>BBH', 0, 17, n) + struct.pack('>4H', 5353, 5353, n, 0) + q) or 0xffff
    h = struct.pack('>BBHHHBBH', 0x45, 0, 20 + n, 0, 0x4000, 255, 17, 0) + my_ip + ip
    return mac + my_mac + struct.pack('>H', ETH_IP) + h[:10] + struct.pack('>H', csum(h)) + h[12:] + struct.pack('>4H', 5353, 5353, n, u) + q


def connections(port, files=('/proc/net/tcp', '/proc/net/tcp6')):     # (someone listens there, addresses connected to it)
    listens, there = False, set()
    for f in files:
        try: lines = open(f).read().splitlines()[1:]
        except OSError: continue
        for l in lines:
            c = l.split()
            if int(c[1].rsplit(':', 1)[1], 16) != port: continue
            if c[3] == '0A': listens = True
            elif c[3] == '01': there.add(ip_t(struct.pack('=I', int(c[2].rsplit(':', 1)[0][-8:], 16))))
    return listens, there


def log(t): print(t, flush=True)


class Finder:
    def __init__(self, cfg, state_dir=None, run_dir=None):
        self.iface = cfg.get('interface', 'wlan0'); self.every = cfg.get('everySeconds', 30); self.scan_every = cfg.get('searchSeconds', 600)
        self.port = cfg.get('signalkPort', 3000); self.host = cfg.get('hostname') or socket.gethostname()
        self.learned_file = state_dir and os.path.join(state_dir, 'learned.json'); self.run_dir = run_dir
        try: self.learned = json.load(open(self.learned_file))
        except (OSError, ValueError, TypeError): self.learned = {}
        if not isinstance(self.learned, dict): self.learned = {}
        self.dev = []
        for d in cfg['devices']:
            k = self.learned.get(d['name']) or {}
            try: mac = mac_b(d.get('mac') or k.get('mac') or '')
            except ValueError: mac = b''
            ip = ip_b(k['ip'] if d.get('mac') and k.get('mac') == d['mac'].lower() and k.get('ip') else d['ip'])
            self.dev.append({'name': d['name'], 'ip': ip, 'mac': mac if good_mac(mac) else None, 'display': bool(d.get('display')),
                             'seen': None, 'missed': 0, 'there': None, 'searched': -1e9, 'helped': False, 'names': 0, 'ipfix': 0})
        self.s = None; self.scan = []

    def open(self):
        s = socket.socket(socket.AF_PACKET, socket.SOCK_RAW, socket.htons(ETH_ARP)); s.bind((self.iface, ETH_ARP)); s.setblocking(False)
        self.s = s

    def me(self):                                                     # the Pi's own address now, and the network's size
        r = lambda n: fcntl.ioctl(self.s, n, struct.pack('256s', self.iface.encode()[:15]))
        self.my_mac, self.my_ip, self.mask = r(0x8927)[18:24], r(0x8915)[20:24], r(0x891b)[20:24]

    def same_net(self, ip): return all(a & m == b & m for a, b, m in zip(ip, self.my_ip, self.mask))

    def save(self):
        if not self.learned_file: return
        try:
            with open(self.learned_file + '.new', 'w') as f: json.dump(self.learned, f)
            os.replace(self.learned_file + '.new', self.learned_file)
        except OSError as e: log('could not store what was learned: %s' % e)

    def heard(self, p, now):
        a = arp_read(p)
        if not a or not good_mac(a[0]) or not self.same_net(a[1]) or a[1] == self.my_ip: return
        mac, ip, answer = a
        for d in self.dev:
            if d['mac'] is None and d['ip'] == ip and all(x['mac'] != mac for x in self.dev):
                d['mac'] = mac; self.learned[d['name']] = {'mac': mac_t(mac), 'ip': ip_t(ip)}; self.save(); log('%s: hardware address learned' % d['name'])
            if d['mac'] != mac or not answer: continue
            if d['ip'] != ip:
                log('%s: now at %s (was %s)' % (d['name'], ip_t(ip), ip_t(d['ip'])))
                d['ip'] = ip; self.learned[d['name']] = {'mac': mac_t(mac), 'ip': ip_t(ip)}; self.save()
            if d['there'] is not True: log('%s: there' % d['name'])
            d['seen'] = now; d['missed'] = 0; d['there'] = True

    def neighbors(self):
        o = subprocess.run(['ip', '-4', 'neigh', 'show', 'dev', self.iface], capture_output=True, text=True, timeout=5).stdout
        n = {}
        for l in o.splitlines():
            m = re.match(r'(\S+)(?:.* lladdr (\S+))?.* (\S+)\s*$', l)
            if m: n[m[1]] = (m[2], m[3])
        return n

    def round(self, now):
        n = None
        for d in self.dev:
            if not d['mac']:
                m = (n := n if n is not None else self.neighbors()).get(ip_t(d['ip']))
                if m and m[0] and m[1] in ('REACHABLE', 'STALE', 'DELAY', 'PROBE'): self.heard_kernel(d, mac_b(m[0]))
                if not d['mac']: continue
            d['missed'] += 1                                          # set to 0 by the answer
            if d['missed'] == 4 and d['there'] is not False: d['there'] = False; log('%s: not there' % d['name'])
            if d['missed'] >= 4 and now - d['searched'] >= self.scan_every and not self.scan: self.search(d, now)
            if self.same_net(d['ip']): self.send(arp_ask(self.my_mac, self.my_ip, d['mac'], d['ip']))

    def heard_kernel(self, d, mac):
        if good_mac(mac) and all(x['mac'] != mac for x in self.dev):
            d['mac'] = mac; self.learned[d['name']] = {'mac': mac_t(mac), 'ip': ip_t(d['ip'])}; self.save(); log('%s: hardware address learned' % d['name'])

    def search(self, d, now):
        d['searched'] = now; m = struct.unpack('>I', self.mask)[0]; net = struct.unpack('>I', self.my_ip)[0] & m
        if ~m & 0xffffffff > 1023: return                             # a big network: don't
        self.scan = [(d['mac'], struct.pack('>I', net + i)) for i in range(1, ~m & 0xffffffff)]

    def put_back(self):                                               # the Pi itself lost a device that just answered
        there = [d for d in self.dev if d['there'] and d['missed'] == 0]
        if not there: return
        n = self.neighbors()
        for d in there:
            mac, st = n.get(ip_t(d['ip']), (None, None))
            if mac == mac_t(d['mac']) and st != 'FAILED' or st == 'PERMANENT': continue
            r = subprocess.run(['ip', 'neigh', 'replace', ip_t(d['ip']), 'lladdr', mac_t(d['mac']), 'nud', 'stale', 'dev', self.iface], capture_output=True, text=True, timeout=5)
            d['ipfix'] += r.returncode == 0
            if r.returncode: log('%s: address not put back: %s' % (d['name'], r.stderr.strip()[:100]))

    def names(self):
        listens, conn = connections(self.port)
        for d in self.dev:
            if not d['display']: continue
            need = listens and bool(d['there']) and ip_t(d['ip']) not in conn
            if need: self.send(name_frame(self.my_mac, self.my_ip, d['mac'], d['ip'], self.host)); d['names'] += 1
            if need != d['helped']: d['helped'] = need; log('%s: %s' % (d['name'], 'no connection to Signal K, sending the Pi\'s name' if need else 'connected to Signal K' if ip_t(d['ip']) in conn else 'gone'))

    def send(self, p):
        try: self.s.send(p)
        except BlockingIOError: pass

    def state(self, now):
        if not self.run_dir: return
        s = {'time': time.strftime('%H:%M:%S'), 'devices': [{'name': d['name'], 'ip': ip_t(d['ip']), 'known': bool(d['mac']), 'there': d['there'],
             'answered': None if d['seen'] is None else round(now - d['seen'], 1), 'helping': d['helped'], 'namesSent': d['names'], 'putBack': d['ipfix']} for d in self.dev]}
        try:
            with open(self.run_dir + '/state.new', 'w') as f: json.dump(s, f)
            os.replace(self.run_dir + '/state.new', self.run_dir + '/state.json')
        except OSError: pass

    def run(self):
        nxt = tick = 0; fix = None; down = False
        while True:
            try:
                if not self.s: self.open()
                now = time.monotonic()
                if now >= nxt: self.me(); self.round(now); nxt = now + self.every; fix = now + min(2, self.every / 2)
                if fix and now >= fix: self.put_back(); fix = None; self.state(now)
                if now >= tick and hasattr(self, 'my_ip'): self.names(); tick = now + 0.5
                for mac, ip in self.scan[:5]: self.send(arp_ask(self.my_mac, self.my_ip, mac, ip))   # 50 a second
                self.scan = self.scan[5:]
                end = time.monotonic() + (0.1 if self.scan else 0.5)
                while (left := end - time.monotonic()) > 0:
                    self.s.settimeout(left)
                    try: p = self.s.recv(256)
                    except TimeoutError: break
                    self.heard(p, time.monotonic())
                self.s.setblocking(False)
                if down: down = False; log('network is back')
            except (OSError, subprocess.SubprocessError) as e:        # Wi-Fi away: keep trying
                if not down: down = True; log('network not ready: %s' % e)
                if self.s: self.s.close(); self.s = None
                nxt = 0; self.scan = []; time.sleep(2)


if __name__ == '__main__':
    Finder(json.load(open(sys.argv[1])), os.environ.get('STATE_DIRECTORY'), os.environ.get('RUNTIME_DIRECTORY')).run()
