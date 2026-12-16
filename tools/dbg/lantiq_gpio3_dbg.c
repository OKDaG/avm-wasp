// SPDX-License-Identifier: GPL-2.0-only
/*
 * lantiq_gpio3_dbg: debug only. Put VR9 GPIO 3 into its alternate function 1
 * (CGU, clkout2 in mainline pinctrl-xway.c) with the direction left as an
 * input, as FRITZ!OS does early at boot [CR 7490/A-0021 §2]. Logs the port 0
 * pad registers and the CGU IFCCR before and after; restores the pad registers
 * on unload. The pin is unclaimed under OpenWrt on the 7490.
 *
 * Register layout from mainline drivers/pinctrl/pinctrl-xway.c (port 0 at the
 * pinmux base 0x1e100b10: OUT 0x00, IN 0x04, DIR 0x08, ALT0 0x0c, ALT1 0x10,
 * OD 0x14) and arch/mips/lantiq/xway/sysctrl.c (CGU 0x1f103000, IFCCR_VR9 0x24).
 * Raw (native big endian) accessors as ltq_r32/ltq_w32: readl() would swap.
 */
#include <linux/io.h>
#include <linux/module.h>

#define P0_BASE		0x1e100b10
#define CGU_BASE	0x1f103000
#define CGU_IFCCR_VR9	0x24
#define PIN		3

static void __iomem *p0, *cgu;
static u32 saved_dir, saved_alt0, saved_alt1;

static void dump(const char *when)
{
	pr_info("gpio3_dbg %s: OUT %08x IN %08x DIR %08x ALT0 %08x ALT1 %08x OD %08x IFCCR %08x\n",
		when, __raw_readl(p0), __raw_readl(p0 + 0x04), __raw_readl(p0 + 0x08),
		__raw_readl(p0 + 0x0c), __raw_readl(p0 + 0x10), __raw_readl(p0 + 0x14),
		__raw_readl(cgu + CGU_IFCCR_VR9));
}

static int __init gpio3_dbg_init(void)
{
	p0 = ioremap(P0_BASE, 0x30);
	cgu = ioremap(CGU_BASE, 0x100);
	if (!p0 || !cgu)
		return -ENOMEM;
	dump("before");
	saved_dir = __raw_readl(p0 + 0x08);
	saved_alt0 = __raw_readl(p0 + 0x0c);
	saved_alt1 = __raw_readl(p0 + 0x10);
	__raw_writel(saved_dir & ~BIT(PIN), p0 + 0x08);	/* input */
	__raw_writel(saved_alt1 & ~BIT(PIN), p0 + 0x10);	/* AS1 = 0 */
	__raw_writel(saved_alt0 | BIT(PIN), p0 + 0x0c);	/* AS0 = 1: CGU */
	dump("after");
	return 0;
}

static void __exit gpio3_dbg_exit(void)
{
	u32 m = BIT(PIN);

	__raw_writel((__raw_readl(p0 + 0x0c) & ~m) | (saved_alt0 & m), p0 + 0x0c);
	__raw_writel((__raw_readl(p0 + 0x10) & ~m) | (saved_alt1 & m), p0 + 0x10);
	__raw_writel((__raw_readl(p0 + 0x08) & ~m) | (saved_dir & m), p0 + 0x08);
	dump("restored");
	iounmap(cgu);
	iounmap(p0);
}

module_init(gpio3_dbg_init);
module_exit(gpio3_dbg_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("debug: VR9 GPIO 3 alternate function as in FRITZ!OS");
