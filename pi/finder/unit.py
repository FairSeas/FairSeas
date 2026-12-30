# python3 -I unit.py : the parts that need no network
import importlib.util, os, struct, tempfile
s = importlib.util.spec_from_file_location('f', os.path.join(os.path.dirname(os.path.abspath(__file__)), 'fairseas-finder.py')); f = importlib.util.module_from_spec(s); s.loader.exec_module(f)
M, D, X = f.mac_b('02:00:00:00:00:01'), f.mac_b('02:00:00:00:00:02'), f.mac_b('02:00:00:00:00:09'); I, J = f.ip_b('10.0.0.1'), f.ip_b('10.0.0.2'); n = 0
def ck(c, w):
    global n; n += 1; assert c, w
def ans(mac, ip, op=2): p = bytearray(f.arp_ask(mac, ip, M, I)); p[21] = op; return bytes(p)
ck(f.arp_ask(M, I, D, J)[:6] == D, 'only to that device'); ck(f.arp_read(ans(D, J)) == (D, J, True), 'read answer'); ck(f.arp_read(b'\0' * 60) is None and f.arp_read(b'') is None, 'junk')
p = f.name_frame(M, I, D, J, 'boatpi'); ck(f.csum(p[14:34]) == 0, 'IP checksum'); ck(f.csum(p[26:34] + struct.pack('>BBH', 0, 17, len(p) - 34) + p[34:]) == 0, 'UDP checksum'); ck(p[:6] == D, 'name only to that device')
def new(devs, dir=None): x = f.Finder({'hostname': 'b', 'devices': devs}, dir); x.my_mac, x.my_ip, x.mask = M, I, f.ip_b('255.255.255.0'); return x
x = new([{'name': 'a', 'ip': '10.0.0.2', 'mac': f.mac_t(D)}]); d = x.dev[0]
x.heard(ans(X, J), 1); ck(d['there'] is None, 'another device at that address does not count'); x.heard(ans(D, f.ip_b('10.9.0.2')), 1); ck(d['ip'] == J, 'other network ignored'); x.heard(ans(D, I), 1); ck(d['ip'] == J, "the Pi's own address ignored")
x.heard(ans(D, f.ip_b('10.0.0.7'), 1), 1); ck(d['ip'] == J, 'only an answer moves a device'); x.heard(ans(D, J), 1); ck(d['there'] is True, 'there')
with tempfile.TemporaryDirectory() as t:
    c = [{'name': 'b', 'ip': '10.0.0.5'}, {'name': 'a', 'ip': '10.0.0.2', 'mac': f.mac_t(D)}]
    x = new(c, t); x.heard(ans(X, f.ip_b('10.0.0.5'), 1), 1); ck(x.dev[0]['mac'] == X, 'missing address learned'); ck(new(c, t).dev[0]['mac'] == X, 'and kept')
    open(t + '/learned.json', 'w').write('{broken'); ck(new(c, t).dev[0]['mac'] is None, 'damaged file: starts empty')
    q = os.path.join(t, 'tcp'); open(q, 'w').write('h\n 0: 00000000:0BB8 00000000:0000 0A x\n 1: A101A8C0:0BB8 D901A8C0:C001 01 x\n 2: A101A8C0:0050 6601A8C0:C001 01 x\n 3: 0000000000000000FFFF0000A101A8C0:0BB8 0000000000000000FFFF00006601A8C0:C001 01 x\n')
    ck(f.connections(3000, (q,)) == (True, {'192.168.1.217', '192.168.1.102'}), 'connections read')
print('unit: %d checks, 0 failed' % n)
