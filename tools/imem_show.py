"""The secure firmware's text log and interrupt counters from a .imem file of dump_reset_serial.py. usage: imem_show.py file [lines]"""
import sys, re
b = open(sys.argv[1], 'rb').read(); n = int(sys.argv[2]) if len(sys.argv) > 2 else 60
print('names:', [x.decode() for x in re.findall(rb'[A-Za-z][A-Za-z0-9 _]{4,}', b[0x24000:0x25000])][:80])
for m in re.finditer(rb'(?:\[[0-9a-f]{8,9}\][^\x00]{5,300}?[\r\n]+[\x00]*){3,}', b):
    t = m.group().replace(b'\0', b'').decode('latin1').encode("ascii","replace").decode().splitlines()
    t = [x for x in t if x.strip()]; k = [int(x[1:10], 16) for x in t if re.match(r'\[[0-9a-f]{9}\]', x)]
    print(f'--- at {0x14680000 + m.start():#x}: {len(t)} lines, newest {max(k):x}' if k else '---')
    s = sorted((x for x in t if re.match(r'\[[0-9a-f]{9}\]', x)), key=lambda x: int(x[1:10], 16)); print('\n'.join(s[-n:]))
