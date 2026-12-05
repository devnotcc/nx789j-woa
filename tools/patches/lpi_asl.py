"""NX789J (SM8750) CPU low-power idle for Windows: ACPI _LPI states in the DSDT.

Windows has no idle states without them (Kernel-Processor-Power event 55: "Idle state type: None"), so every idle CPU
only executes WFI. With _LPI, Windows' own ACPI idle code issues PSCI CPU_SUSPEND (FFH entry method = PSCI
power_state). Parameters and timings come from the Android device tree (idle-states node):

  core  "ret"          psci 0x00000004  entry 93/172 us, exit 129/130 us, min residency 560/686 us (cpu0-5 / cpu6-7)
  cluster "ret-pll-off" psci 0x01000054  entry 2150 us, exit 1983 us, min residency 9144 us
  system "apps-pc"      psci 0x0200C354  entry 2800 us, exit 4400 us, min residency 10150 us

All three are retention-type (StateType 0): CPU_SUSPEND returns to the caller, no context is lost. PSCI on this
device (Gunyah) runs in OS-initiated mode and refuses SET_SUSPEND_MODE(platform-coordinated), so cluster/system
states are only granted to the last core of a domain (others get DENIED, harmless).

mode "core": per-CPU WFI + core retention.  mode "full": additionally processor containers SYSM > CL0 (cpu0-5) /
CL1 (cpu6-7) with the cluster and system states.
"""
import re

NUL = "ResourceTemplate () { Register (SystemMemory, 0, 0, 0, 0) }"


def _state(res, lat, parent, psci, name):
    return ("Package (0x0A) { %d, %d, One, Zero, Zero, %d,\n"
            "                    ResourceTemplate () { Register (FFixedHW, 0x20, 0x00, 0x%016X, 0x03) },\n"
            "                    %s, %s, \"%s\" }" % (res, lat, parent, psci, NUL, NUL, name))


def _cpu_lpi(i, parent):
    res, lat = (560, 222) if i < 6 else (686, 302)
    return ("            Name (_LPI, Package (0x05)\n            {\n                Zero, Zero, 0x02,\n"
            "                " + _state(1, 1, 0, 0xFFFFFFFF, "WFI") + ",\n"
            "                " + _state(res, lat, parent, 0x4, "CORE_RET") + "\n            })\n")


def _indent(text, levels):
    pad = "    " * levels
    return "".join(pad + l if l.strip() else l for l in text.splitlines(True))


def patch(asl, mode="full"):
    blocks = []
    for i in range(8):
        m = re.search(r"        Device \(CPU%d\)\n        \{\n.*?\n        \}\n" % i, asl, re.S)
        if not m:
            raise ValueError("CPU%d block not found" % i)
        blocks.append(m.group(0))
    parent = 1 if mode == "full" else 0
    new = [b.replace("        {\n", "        {\n" + _cpu_lpi(i, parent), 1) for i, b in enumerate(blocks)]
    if mode != "full":
        for b, n in zip(blocks, new):
            asl = asl.replace(b, n, 1)
        return asl

    def cluster(name, uid, cpus):
        head = ("            Device (%s)\n            {\n"
                "                Name (_HID, \"ACPI0010\")\n                Name (_UID, 0x%X)\n"
                "                Method (_STA, 0, NotSerialized) { Return (0x0F) }\n" % (name, uid))
        lpi = ("                Name (_LPI, Package (0x04)\n                {\n                    Zero, 0x01000000, One,\n"
               "                    " + _state(9144, 4133, 1, 0x1000054, "CL5_RET_PLL_OFF") + "\n                })\n")
        return head + lpi + "".join(_indent(c, 1) for c in cpus) + "            }\n"

    sysm = ("        Device (SYSM)\n        {\n"
            "            Name (_HID, \"ACPI0010\")\n            Name (_UID, 0x100)\n"
            "            Method (_STA, 0, NotSerialized) { Return (0x0F) }\n"
            "            Name (_LPI, Package (0x04)\n            {\n                Zero, 0x02000000, One,\n"
            "                " + _state(10150, 7200, 0, 0x200C354, "APPS_PC") + "\n            })\n"
            + cluster("CL0", 0x10, new[:6]) + cluster("CL1", 0x11, new[6:]) + "        }\n")
    asl = asl.replace(blocks[0], sysm, 1)
    for b in blocks[1:]:
        asl = asl.replace(b, "", 1)
    return asl
