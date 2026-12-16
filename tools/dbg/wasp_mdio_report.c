// SPDX-License-Identifier: GPL-2.0-only
/*
 * Diagnostic helper for the WASP side: publish three 32-bit values in the
 * boot MDIO slave registers (8 x 16 bit at 0x180b8000, stride 4), which the
 * host reads over MDIO at address 7. One-shot: loads, writes, refuses to
 * stay loaded.
 *
 * Layout: reg0 = 0xd1a6 (marker), reg1 = page, reg2/3 = a (hi/lo),
 *         reg4/5 = b, reg6/7 = c.
 * A value is read from that physical address, unless its bit in "lit" is
 * set: then the parameter itself is published.
 *
 *   insmod wasp_mdio_report.ko page=0 a=0x18050028 b=0x18070000 c=0x19000000
 *   insmod wasp_mdio_report.ko page=4 lit=7 a=123 b=0 c=1
 */
#include <linux/module.h>
#include <linux/io.h>

#define MDIO_SLAVE_BASE	0x180b8000
#define MARKER		0xd1a6

static uint page;
module_param(page, uint, 0444);
static uint lit;
module_param(lit, uint, 0444);
static ulong a, b, c;
module_param(a, ulong, 0444);
module_param(b, ulong, 0444);
module_param(c, ulong, 0444);

static u32 fetch(ulong v, int idx)
{
	void __iomem *p;
	u32 r;

	if (lit & BIT(idx))
		return v;
	p = ioremap(v & ~3UL, 4);
	if (!p)
		return 0xbadbad00;
	r = __raw_readl(p);
	iounmap(p);
	return r;
}

static int __init wasp_mdio_report_init(void)
{
	void __iomem *m = ioremap(MDIO_SLAVE_BASE, 0x20);
	u32 v[3];
	int i;

	if (!m)
		return -ENOMEM;
	v[0] = fetch(a, 0);
	v[1] = fetch(b, 1);
	v[2] = fetch(c, 2);

	__raw_writel(MARKER, m + 0 * 4);
	__raw_writel(page & 0xffff, m + 1 * 4);
	for (i = 0; i < 3; i++) {
		__raw_writel(v[i] >> 16, m + (2 + 2 * i) * 4);
		__raw_writel(v[i] & 0xffff, m + (3 + 2 * i) * 4);
	}
	iounmap(m);
	return -EAGAIN;	/* one-shot */
}
module_init(wasp_mdio_report_init);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("WASP register report over the boot MDIO slave");
