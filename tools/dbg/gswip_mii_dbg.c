// SPDX-License-Identifier: GPL-2.0-only
/*
 * Diagnostic helper: show (and optionally set) the RGMII clock delays of
 * GSWIP MII port 5 on Lantiq VR9, the link to the WASP wifi SoC of the
 * FRITZ!Box x490. Loads, does its job, and refuses to stay loaded.
 *
 *   insmod gswip_mii_dbg.ko             # print CFG/PCDU of ports 0, 1, 5
 *   insmod gswip_mii_dbg.ko tx=3 rx=2   # set PCDU5 delays, then print
 *   insmod gswip_mii_dbg.ko cfg5_ldclkdis=0   # clear MII_CFG5 bit 12
 *
 * Register layout as in drivers/net/dsa/lantiq_gswip.c (MII block,
 * third "reg" resource of the switch node).
 */
#include <linux/module.h>
#include <linux/io.h>
#include <linux/bits.h>

#define MII_BASE	0x1e10b1d8
#define MII_SIZE	0x30
#define MII_CFG(p)	(0x2 * (p))
#define MII_PCDU0	0x01
#define MII_PCDU1	0x03
#define MII_PCDU5	pcdu5_off
#define PCDU_TXDLY	GENMASK(2, 0)
#define PCDU_RXDLY	GENMASK(9, 7)

/* lantiq_gswip.c uses 0x05; the CFGp/PCDUp interleaving suggests 0x0b */
static int pcdu5_off = 0x05;
module_param(pcdu5_off, int, 0444);
MODULE_PARM_DESC(pcdu5_off, "word offset of MII_PCDU5 in the MII block");
static int tx = -1;
module_param(tx, int, 0444);
MODULE_PARM_DESC(tx, "PCDU5 TX delay 0..7 (-1: leave)");
static int rx = -1;
module_param(rx, int, 0444);
MODULE_PARM_DESC(rx, "PCDU5 RX delay 0..7 (-1: leave)");
static int cfg5_ldclkdis = -1;
module_param(cfg5_ldclkdis, int, 0444);
MODULE_PARM_DESC(cfg5_ldclkdis, "MII_CFG5 bit 12 link-down clock disable: 0/1 (-1: leave)");

static void dump(void __iomem *mii, const char *when)
{
	int i;

	for (i = 0; i < MII_SIZE / 4; i++)
		pr_info("gswip_mii_dbg %s: word 0x%02x = %08x\n", when, i,
			__raw_readl(mii + i * 4));
	pr_info("gswip_mii_dbg %s: CFG0=%08x CFG1=%08x CFG5=%08x PCDU0=%08x PCDU1=%08x PCDU5=%08x (tx=%lu rx=%lu)\n",
		when,
		__raw_readl(mii + MII_CFG(0) * 4), __raw_readl(mii + MII_CFG(1) * 4),
		__raw_readl(mii + MII_CFG(5) * 4), __raw_readl(mii + MII_PCDU0 * 4),
		__raw_readl(mii + MII_PCDU1 * 4), __raw_readl(mii + MII_PCDU5 * 4),
		(unsigned long)(__raw_readl(mii + MII_PCDU5 * 4) & PCDU_TXDLY),
		(unsigned long)((__raw_readl(mii + MII_PCDU5 * 4) & PCDU_RXDLY) >> 7));
}

static int __init gswip_mii_dbg_init(void)
{
	void __iomem *mii = ioremap(MII_BASE, MII_SIZE);
	u32 val;

	if (!mii)
		return -ENOMEM;

	dump(mii, "before");
	if (cfg5_ldclkdis >= 0) {
		val = __raw_readl(mii + MII_CFG(5) * 4);
		val = cfg5_ldclkdis ? (val | BIT(12)) : (val & ~BIT(12));
		__raw_writel(val, mii + MII_CFG(5) * 4);
	}
	if (tx >= 0 || rx >= 0 || cfg5_ldclkdis >= 0) {
		val = __raw_readl(mii + MII_PCDU5 * 4);
		if (tx >= 0)
			val = (val & ~PCDU_TXDLY) | (tx & 0x7);
		if (rx >= 0)
			val = (val & ~PCDU_RXDLY) | ((rx & 0x7) << 7);
		__raw_writel(val, mii + MII_PCDU5 * 4);
		dump(mii, "after");
	}
	iounmap(mii);
	return -EAGAIN;	/* one-shot: do not stay loaded */
}
module_init(gswip_mii_dbg_init);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("GSWIP MII port 5 delay diagnostics");
