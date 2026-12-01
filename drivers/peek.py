"""usage: python peek.py ADDR[:COUNT] | w:ADDR=VAL | d:MICROSECONDS ...   (hex)   runs nxpeek.sys on the phone, prints results.
Install once: copy nxpeek.sys and create the service (done by this script when missing)."""
import struct, subprocess, sys
SSH = ['ssh', '-o', 'BatchMode=yes', '-o', 'ConnectTimeout=20', 'nx@PHONE_IP']

def parse(args):
    ops = []
    for a in args:
        if a.startswith('w:'):
            addr, val = a[2:].split('=')
            ops.append((1, int(addr, 16), int(val, 16)))
        elif a.startswith('d:'):
            ops.append((2, 0, int(a[2:])))
        else:
            addr, _, count = a.partition(':')
            ops += [(0, int(addr, 16) + 4 * i, 0) for i in range(int(count or '1', 16))]
    return ops

def run(ops):
    blob = b''.join(struct.pack('<3I', *o) for o in ops)
    ps = ('$ErrorActionPreference="Stop"; $k="HKLM:\\SYSTEM\\CurrentControlSet\\Services\\nxpeek"; '
          'if (-not (Test-Path $k)) { sc.exe create nxpeek type= kernel start= demand binPath= "system32\\drivers\\nxpeek.sys" | Out-Null }; '
          f'$b=[Convert]::FromHexString("{blob.hex()}") 2>$null; '
          f'$h="{blob.hex()}"; $b=[byte[]]::new($h.Length/2); for($i=0;$i -lt $b.Length;$i++){{$b[$i]=[Convert]::ToByte($h.Substring(2*$i,2),16)}}; '
          'New-ItemProperty $k -Name Ops -Value $b -PropertyType Binary -Force | Out-Null; '
          'sc.exe stop nxpeek | Out-Null; $s = sc.exe start nxpeek; if ($LASTEXITCODE) { $s; exit 1 }; '
          '"OUT " + ((Get-ItemProperty $k).Out | % { $_.ToString("x2") }) -join ""; sc.exe stop nxpeek | Out-Null')
    ps = ps.replace(f'$b=[Convert]::FromHexString("{blob.hex()}") 2>$null; ', '')
    ps = ps.replace('"OUT " + ((Get-ItemProperty $k).Out | % { $_.ToString("x2") }) -join ""',
                    '"OUT " + (((Get-ItemProperty $k).Out | % { $_.ToString("x2") }) -join "")')
    r = subprocess.run(SSH + [ps], capture_output=True, text=True, timeout=90)
    for line in r.stdout.splitlines():
        if line.startswith('OUT '):
            raw = bytes.fromhex(line[4:].strip())
            return list(struct.unpack('<%dI' % (len(raw) // 4), raw))
    raise SystemExit('failed: ' + r.stdout + r.stderr[-800:])

if __name__ == '__main__':
    ops = parse(sys.argv[1:])
    for (op, addr, val), out in zip(ops, run(ops)):
        if op == 0:
            print(f'{addr:08x} = {out:08x}')
        elif op == 1:
            print(f'{addr:08x} <- {val:08x} (now {out:08x})')
