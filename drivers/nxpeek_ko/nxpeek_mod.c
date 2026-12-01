// SPDX-License-Identifier: GPL-2.0
// Android twin of nxpeek: insmod nxpeek_mod.ko ops=op,addr,val,... (0 read, 1 write+readback, 2 delay us, 3 set bits, 4 clear bits).
// Reads are printed to the kernel log as "nxpeek R <addr> <val>". Loading fails on purpose, so nothing stays loaded.
#include <linux/module.h>
#include <linux/io.h>
#include <linux/delay.h>

static uint ops[1536];
static int nops;
module_param_array(ops, uint, &nops, 0400);

static int __init nxpeek_init(void)
{
	int i;

	for (i = 0; i + 2 < nops; i += 3) {
		u32 op = ops[i], addr = ops[i + 1], val = ops[i + 2];
		void __iomem *p;

		if (op == 2) {
			if (val > 1000)
				usleep_range(val, val + 100);
			else
				udelay(val);
			continue;
		}
		if (addr & 3)
			continue;
		p = ioremap(addr & ~0xfffu, 0x1000);
		if (!p)
			continue;
		if (op == 3 || op == 4) {	/* set / clear bits, for registers Linux shares */
			u32 v = readl(p + (addr & 0xfff));

			writel(op == 3 ? v | val : v & ~val, p + (addr & 0xfff));
			readl(p + (addr & 0xfff));
		} else if (op == 1) {
			writel(val, p + (addr & 0xfff));
			readl(p + (addr & 0xfff));
		} else {
			pr_info("nxpeek R %08x %08x\n", addr, readl(p + (addr & 0xfff)));
		}
		iounmap(p);
	}
	pr_info("nxpeek done %d\n", nops / 3);
	return -EAGAIN;
}
module_init(nxpeek_init);
MODULE_LICENSE("GPL");
