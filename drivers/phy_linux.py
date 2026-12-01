"""Linux sm8750_qmp_gen3x2 PCIe PHY tables (from torvalds/linux phy-qcom-qmp-pcie.c), as (phy offset, value)."""
def P(s): return [tuple(int(x, 16) for x in t.split(':')) for t in s.split()]
SERDES = P("c0:1 cc:62 d0:2 60:f8 64:1 0:93 4:1 e0:90 e4:82 f4:7 70:2 10:2 74:16 14:16 78:36 18:36 110:8 bc:a 120:42 80:4 84:d 20:a 24:1a 88:41 28:34 90:ab 94:aa 98:1 30:55 34:55 38:1 140:14 164:34 3c:1 1c:4 174:16 1bc:f 170:a0")
TX = P("84:35 8c:10 90:31 94:7f e4:2 40:8 3c:14")
RX = P("1a4:38 dc:11 160:bf 164:bf 168:b7 16c:ea 15c:3f 174:9 178:49 17c:1b 180:9c 170:d1 188:9 18c:49 190:1b 194:9c 184:d1 c4:3e c8:1e cc:d2 8:9 14:5 4c:8 50:8 d8:9 118:1c 11c:60 f8:7 1f8:8")
PCS = P("dc:5 188:77 198:b 1e0:f 1d0:8c 168:17 170:2e")
MISC = P("a4:1e f4:27 c:1d 14:7 20:c1 94:0")
def table():
    t = [(o, v) for o, v in SERDES]
    for base in (0x1000, 0x1800): t += [(base + o, v) for o, v in TX]
    for base in (0x1200, 0x1a00): t += [(base + o, v) for o, v in RX]
    t += [(0x400 + o, v) for o, v in PCS] + [(0x800 + o, v) for o, v in MISC]
    return t
