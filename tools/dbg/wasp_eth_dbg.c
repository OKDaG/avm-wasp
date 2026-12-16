// SPDX-License-Identifier: GPL-2.0-only
/*
 * Diagnostic helper for the WASP side (QCA9558): set the RGMII clock
 * control of GE0 (PLL ETH_XMII) and the delay fields of GMAC ETH_CFG.
 * Loads, does its job, and refuses to stay loaded.
 *
 *   insmod wasp_eth_dbg.ko                       # log current values
 *   insmod wasp_eth_dbg.ko xmii=0x16000000 txd=1 txe=1
 *
 * Layout from arch/mips/include/asm/mach-ath79/ar71xx_regs.h.
 */
#include <linux/module.h>
#include <linux/io.h>

#define PLL_BASE	0x18050000
#define ETH_XMII	0x28
#define GMAC_BASE	0x18070000
#define ETH_CFG		0x00
#define RXD_SHIFT	14
#define RDV_SHIFT	16
#define TXD_SHIFT	18
#define TXE_SHIFT	20

static char *xmii;
module_param(xmii, charp, 0444);
static int txd = -1, txe = -1, rxd = -1, rdv = -1;
module_param(txd, int, 0444);
module_param(txe, int, 0444);
module_param(rxd, int, 0444);
module_param(rdv, int, 0444);

static u32 setf(u32 v, int f, int shift)
{
	if (f < 0)
		return v;
	return (v & ~(0x3 << shift)) | ((f & 0x3) << shift);
}

static int __init wasp_eth_dbg_init(void)
{
	void __iomem *pll = ioremap(PLL_BASE, 0x100);
	void __iomem *gmac = ioremap(GMAC_BASE, 0x58);
	u32 x, c;

	if (!pll || !gmac)
		goto out;

	x = __raw_readl(pll + ETH_XMII);
	c = __raw_readl(gmac + ETH_CFG);
	pr_info("wasp_eth_dbg before: ETH_XMII=%08x ETH_CFG=%08x\n", x, c);

	if (xmii) {
		u32 nx;

		if (!kstrtou32(xmii, 0, &nx))
			__raw_writel(nx, pll + ETH_XMII);
	}
	c = setf(c, txd, TXD_SHIFT);
	c = setf(c, txe, TXE_SHIFT);
	c = setf(c, rxd, RXD_SHIFT);
	c = setf(c, rdv, RDV_SHIFT);
	if (txd >= 0 || txe >= 0 || rxd >= 0 || rdv >= 0)
		__raw_writel(c, gmac + ETH_CFG);

	pr_info("wasp_eth_dbg after: ETH_XMII=%08x ETH_CFG=%08x\n",
		__raw_readl(pll + ETH_XMII), __raw_readl(gmac + ETH_CFG));
out:
	if (pll)
		iounmap(pll);
	if (gmac)
		iounmap(gmac);
	return -EAGAIN;	/* one-shot: do not stay loaded */
}
module_init(wasp_eth_dbg_init);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("QCA955x GE0 RGMII timing diagnostics");
