// SPDX-License-Identifier: GPL-2.0-only
/*
 * wasp_pcie_probe: bare-metal PCIe check on the WASP (QCA9558), loaded as
 * stage-2 image like wasp_mon. Reports PCIe root complex state over GE0
 * (ethertype 0x88b5, "WDBG" frames, read with wrecv), from safe to risky:
 *   seq 0: reset/PLL/GPIO registers as left by the netboot firmware
 *   seq 1: RC0 ctrl/CRP registers
 *   seq 2/3: RC0 after the pci-ar724x init sequence (+100 ms, +1 s)
 *   seq 4: RC1 ctrl registers
 *   seq 5: marker "about to read RC0 config space"
 *   seq 6: RC0 config space dwords 0..3 (vendor/device ...)
 * -DCRP_SETUP writes the vendor's CRP command/window values before the read.
 * seq 5 carries 0x5afe0000 | polls (ms until link up, 2000 = never); the
 * config read is skipped (0xdead0000) while the link is down.
 * -DPHY_INIT first writes the PCIe PHY like the netboot firmware,
 * -DINIT_RST sets PCIE_APP bit 3 after the bring-up (stage 1 does).
 * -DPLL_INIT first redoes the vendor's PCIe PLL setup.
 * Before the config read an exception catcher is installed; a bus error is
 * reported as seq 20 (Cause, EPC, BadVAddr) and seq 21 (PCIe error regs,
 * as the vendor's die notifier dumps them). seq 10/11: EBase/Status and the
 * same error regs right before the read.
 * Built with -DAVM_SEQ the RC0 bring-up follows the vendor firmware
 * (PERSTN_RCPHY toggle, GPIO 23 WLAN reset pulse, CRP setup) instead.
 * -DNO_INIT skips every bring-up step and uses the link exactly as the netboot
 * firmware left it; the sticky AER status (CRP+0x104/0x110) is cleared first,
 * so seq 11/21 show only errors raised from here on. With -DCLR_INITRST it
 * first clears PCIE_APP bit 3 (INIT_RST) left set by FW1, as FW2 does (A-0019).
 * -DPHY_CC8=<val> (experiment) first writes 0x18116cc8 (0 on box 1, set on a
 * working box) and dumps seq 0 again.
 * -DNO_DITHER (experiment) then clears bit 31 of 0x18050010 (PCIe PLL dither).
 * Every frame is sent three times; a hang shows as missing later frames.
 */
typedef unsigned int u32;
typedef unsigned char u8;

#define KSEG1(a)	((volatile u32 *)(0xa0000000u | (a)))
#define R(a)		(*KSEG1(a))

#define GE0		0x19000000u
#define BUF_PHYS	0x01b00000u
#define DESC_PHYS	0x01b01000u
#define DESC_EMPTY	(1u << 31)

#define RST_RESET	0x1806001cu
#define PLL_PCIE	0x1805000cu
#define RC0_CTRL	0x180f0000u
#define RC0_CRP		0x180c0000u
#define RC1_CTRL	0x18280000u
#define RST_MISC2	0x180600bcu
#define GPIO_OE		0x18040000u
#define GPIO_SET	0x1804000cu
#define GPIO_CLEAR	0x18040010u

__asm__(".section .text.start, \"ax\"\n"
	".globl _start\n"
	"_start:\n"
	"	li	$sp, 0x81bff000\n"
	"	j	main\n"
	"	nop\n"
	".previous\n");

static void put32(volatile u8 *p, u32 v)
{
	p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v;
}

static void delay(u32 n)
{
	volatile u32 i;

	for (i = 0; i < n; i++)
		;
}

static u32 count(void)
{
	u32 c;

	__asm__ __volatile__("mfc0 %0, $9" : "=r"(c));
	return c;
}

static void mdelay(u32 ms)
{
	u32 i, t;

	for (i = 0; i < ms; i++) {
		t = count();
		while (count() - t < 400000)
			;
	}
}

static void send(u32 len)
{
	volatile u32 *desc = KSEG1(DESC_PHYS);
	u32 t;

	desc[0] = BUF_PHYS;
	desc[2] = DESC_PHYS;
	desc[3] = 0;
	desc[1] = len & 0xfff;
	R(GE0 + 0x184) = DESC_PHYS;
	R(GE0 + 0x180) = 1;
	for (t = 0; t < 1000000 && !(desc[1] & DESC_EMPTY); t++)
		;
	desc[1] = DESC_EMPTY;
	R(GE0 + 0x188) = 1;
}

/* frame with n (addr, value) pairs; values[] given, or read from addr if vals == 0 */
static void frame(u32 seq, const u32 *addrs, u32 n, const u32 *vals)
{
	volatile u8 *buf = (volatile u8 *)(0xa0000000u | BUF_PHYS);
	u32 i, len, rep;
	u32 v[64];

	for (i = 0; i < n; i++)
		v[i] = vals ? vals[i] : R(addrs[i]);
	for (rep = 0; rep < 3; rep++) {
		for (i = 0; i < 6; i++)
			buf[i] = 0xff;
		buf[6] = 0x02; buf[7] = 0; buf[8] = 0; buf[9] = 0; buf[10] = 0; buf[11] = 1;
		buf[12] = 0x88; buf[13] = 0xb5;
		buf[14] = 'W'; buf[15] = 'D'; buf[16] = 'B'; buf[17] = 'G';
		put32(buf + 18, seq);
		len = 22;
		for (i = 0; i < n; i++) {
			put32(buf + len, addrs[i]);
			put32(buf + len + 4, v[i]);
			len += 8;
		}
		while (len < 60)
			buf[len++] = 0;
		send(len);
		delay(3000000);
	}
}

/*
 * Exception catcher: a bus error on the config read lands here (via a
 * trampoline at EBase + 0x180). Save Cause/EPC/BadVAddr, then "return" to
 * recovered(), which reports them together with the PCIe error registers.
 */
#define SAVE ((volatile u32 *)0xa1b02000u)

__asm__(".text\n"
	".set push\n.set noreorder\n.set noat\n"
	".globl exc_handler\n"
	"exc_handler:\n"
	"	lui	$k0, 0xa1b0\n"
	"	ori	$k0, $k0, 0x2000\n"
	"	mfc0	$k1, $13\n	sw	$k1, 0($k0)\n"
	"	mfc0	$k1, $14\n	sw	$k1, 4($k0)\n"
	"	mfc0	$k1, $8\n	sw	$k1, 8($k0)\n"
	"	lui	$k1, 0x600d\n	ori	$k1, $k1, 0xfa11\n	sw	$k1, 12($k0)\n"
	"	la	$k1, recovered\n"
	"	mtc0	$k1, $14\n"
	"	ehb\n"
	"	eret\n"
	"	nop\n"
	".globl recovered\n"
	"recovered:\n"
	"	li	$sp, 0x81bfe000\n"
	"	j	after_fault\n"
	"	nop\n"
	".set pop\n");

extern char exc_handler[];

static const u32 err_regs[] = {
	0x180f0004, 0x180f0018, 0x180f001c, 0x180f0030, 0x180f0034,
	0x180f004c, 0x180f0054, 0x180c0004, 0x180c0104, 0x180c0110,
};

static void frame(u32 seq, const u32 *addrs, u32 n, const u32 *vals);

void after_fault(void)
{
	u32 a[4] = { 0xc0de0013, 0xc0de0014, 0xc0de0008, 0xc0de0000 };
	u32 v[4];
	int i;

	for (i = 0; i < 4; i++)
		v[i] = SAVE[i];
#ifdef RETRY
	/*
	 * Retry the config read after the link has come back (the vendor resets
	 * and rescans after a PCIe error, A-0019). seq 22: attempt << 16 | ms
	 * until link up, then the vendor/device dword. A new fault comes back here.
	 */
	{
		u32 n = SAVE[4], p;
		u32 ra[2] = { 0xc0de0020, 0x14000000 }, rv[2];

		SAVE[4] = n + 1;
		frame(20, a, 4, v);
		frame(21, err_regs, sizeof(err_regs) / 4, 0);
		if (n < 8) {
			for (p = 0; p < 3000 && !(R(RC0_CTRL + 0x18) & 1); p++)
				mdelay(1);
			mdelay(200);
			R(RC0_CRP + 0x104) = 0xffffffffu;
			R(RC0_CRP + 0x110) = 0xffffffffu;
			R(RC0_CRP + 0x04) = 0x356;
			rv[0] = (n << 16) | p;
			rv[1] = R(0x14000000);
			for (;;) {
				frame(22, ra, 2, rv);
				frame(21, err_regs, sizeof(err_regs) / 4, 0);
				delay(40000000);
			}
		}
	}
#endif
	for (;;) {
		frame(20, a, 4, v);	/* cause, epc, badvaddr, 0x600dfa11 */
		frame(21, err_regs, sizeof(err_regs) / 4, 0);
		delay(40000000);
	}
}

static void install_handler(u32 *ebase_out, u32 *status_out)
{
	u32 ebase, status, tramp, i;
	volatile u32 *vec;
	u32 h = (u32)exc_handler;

	__asm__ __volatile__("mfc0 %0, $15, 1" : "=r"(ebase));
	__asm__ __volatile__("mfc0 %0, $12" : "=r"(status));
	*ebase_out = ebase;
	*status_out = status;
	tramp = (ebase & 0x3ffff000u) + 0x180;	/* kseg0 address of the vector */
	tramp |= 0x80000000u;
	/* write back + invalidate D, invalidate I for the vector lines */
	for (i = 0; i < 32; i += 4) {
		__asm__ __volatile__("cache 0x15, 0(%0)" : : "r"(tramp + i));
		__asm__ __volatile__("cache 0x10, 0(%0)" : : "r"(tramp + i));
	}
	vec = (volatile u32 *)(tramp | 0x20000000u);	/* kseg1 alias */
	vec[0] = 0x3c1a0000 | (h >> 16);		/* lui k0, hi */
	vec[1] = 0x375a0000 | (h & 0xffff);		/* ori k0, k0, lo */
	vec[2] = 0x03400008;				/* jr k0 */
	vec[3] = 0;					/* nop */
	for (i = 0; i < 32; i += 4)
		__asm__ __volatile__("cache 0x10, 0(%0)" : : "r"(tramp + i));
	__asm__ __volatile__("sync");
	SAVE[3] = 0;
}

static const u32 base_regs[] = {
	0x1806001c, 0x180600c0, 0x1805000c, 0x18050010, 0x18050014, 0x18050018,
	0x18040000, 0x18040004, 0x18040008, 0x180600b0,
	0x18116cc0, 0x18116cc4, 0x18116cc8, 0x18116290, 0x18050020, 0x180600c4,
};
static const u32 rc0_regs[] = {
	0x18116cc0, 0x18116cc4, 0x180c0104, 0x180c0110,
	0x180f0000, 0x180f0004, 0x180f0008, 0x180f000c, 0x180f0010, 0x180f0014,
	0x180f0018, 0x180f001c, 0x180f004c, 0x180f0050,
	0x180c0000, 0x180c0004, 0x180c0008, 0x180c0010, 0x180c0020, 0x180c0024,
	0x180600bc, 0x18040000, 0x18040008,
};
static const u32 rc1_regs[] = {
	0x18280000, 0x18280018,
};

int main(void)
{
	u32 cfg_addr[4] = { 0x14000000, 0x14000004, 0x14000008, 0x1400000c };
	u32 cfg_val[4];
	u32 marker, polls, r, i, ebase, status;

	R(GE0 + 0x180) = 0;
	delay(100000);
	for (i = 0; i < 64 && (R(GE0 + 0x188) & 1); i++)
		R(GE0 + 0x188) = 1;

	frame(0, base_regs, sizeof(base_regs) / 4, 0);
#ifdef PHY_CC8
	/* experiment: PCIe PHY reg 0x18116cc8 as read on a working box */
	R(0x18116cc8) = PHY_CC8;
	mdelay(1);
	frame(0, base_regs, sizeof(base_regs) / 4, 0);
#endif
	frame(1, rc0_regs, sizeof(rc0_regs) / 4, 0);

#ifdef PHY_INIT
	/* PCIe PHY setup as the netboot firmware (stage 1) does it (A-0016 §1) */
	R(0x18116cc0) = 0x633c8176;
	R(0x18116cc4) = 0x00380000;
	R(0x18116cc0) &= ~0xeu;
	(void)R(0x18116cc0); (void)R(0x18116cc0); (void)R(0x18116cc0);
	R(0x18116cc0) |= 0x8u;
	R(RST_RESET) &= ~(1u << 27);
	R(0x18050020) = (R(0x180600b0) & 0x10) ? 1392 : 625;
	R(0x18116290) = 0x458ba14f;
#endif
#ifdef PLL_INIT
	/* PCIe PLL as the vendor kernel sets it at boot (A-0014 item 2) */
	R(0x18050010) = 0xc00a07fe;
	R(0x18050014) = 0x000a0000;
	R(PLL_PCIE) = 0x40010400;			mdelay(10);
	R(PLL_PCIE) &= ~(1u << 30);			mdelay(1);
	R(PLL_PCIE) &= ~(1u << 16);			mdelay(1);
#endif
#if defined(NO_INIT)
#ifdef CLR_INITRST
	R(RC0_CTRL + 0x00) = 0x0001ffc1;
#endif
#ifdef NO_DITHER
	/* experiment: PCIe refclk spread spectrum (dither) off */
	R(0x18050010) &= ~(1u << 31);			mdelay(10);
#endif
	R(RC0_CRP + 0x104) = 0xffffffffu;		/* W1C uncorrectable status */
	R(RC0_CRP + 0x110) = 0xffffffffu;		/* W1C correctable status */
	R(RC0_CRP + 0x04) = 0x356;
	R(RC0_CRP + 0x20) = 0x1ff01000;
	R(RC0_CRP + 0x24) = 0x1ff01000;
#elif defined(AVM_SEQ)
	/* RC0 bring-up as the vendor firmware does it (A-0014); 10 ms ~ 2e6 loops */
	R(RST_RESET) |= 1u << 7;			mdelay(10);
	R(RST_RESET) |= 1u << 6;			mdelay(10);
	R(RST_MISC2) &= ~(1u << 13);			mdelay(10);	/* PERSTN_RCPHY */
	R(GPIO_OE) &= ~(1u << 23);			/* GPIO 23 output */
	R(RC0_CTRL + 0x18) = 0;
	R(GPIO_CLEAR) = 1u << 23;			mdelay(100);	/* WLAN reset */
	R(RST_MISC2) |= 1u << 13;			mdelay(10);
	R(RST_RESET) &= ~(1u << 7);			mdelay(10);
	R(RST_RESET) &= ~(1u << 6);			mdelay(10);
	R(RC0_CTRL + 0x00) = 0x0001ffc1;		/* LTSSM on */
	R(RC0_CRP + 0x04) = 0x356;
	R(RC0_CRP + 0x20) = 0x1ff01000;
	R(RC0_CRP + 0x24) = 0x1ff01000;
	R(RC0_CTRL + 0x18) = 4;				/* EP_RESET_L */
	R(GPIO_SET) = 1u << 23;				mdelay(100);
#ifdef INIT_RST
	R(RC0_CTRL + 0x00) |= 1u << 3;			mdelay(1);
#endif
#else
	/* pci-ar724x hw_init for qca9550, RC0 = RST_RESET bits 6 (hc), 7 (phy) */
	R(RST_RESET) |= (1u << 6) | (1u << 7);
	delay(2000000);
	R(RST_RESET) &= ~((1u << 6) | (1u << 7));
	R(PLL_PCIE) &= ~(1u << 30);
	R(PLL_PCIE) &= ~(1u << 16);
	R(RC0_CTRL + 0x18) |= 1u << 2;		/* EP_RESET_L */
	R(RC0_CTRL + 0x00) |= 1u << 0;		/* LTSSM enable */
#endif
	/* wait up to ~2 s for link up; report polls needed (2000 = never) */
	for (polls = 0; polls < 2000 && !(R(RC0_CTRL + 0x18) & 1); polls++)
		mdelay(1);
#ifdef CRP_SETUP
	R(RC0_CRP + 0x04) = 0x356;
	R(RC0_CRP + 0x20) = 0x1ff01000;
	R(RC0_CRP + 0x24) = 0x1ff01000;
#endif
	frame(2, rc0_regs, sizeof(rc0_regs) / 4, 0);
	delay(20000000);
	frame(3, rc0_regs, sizeof(rc0_regs) / 4, 0);

	frame(4, rc1_regs, sizeof(rc1_regs) / 4, 0);
	marker = 0x5afe0000 | polls;
	frame(5, &marker, 1, &marker);

	/* vendor steps right before registering the controller (A-0015 §2) */
	R(RC0_CTRL + 0x50) = 0;
	R(RC0_CTRL + 0x4c) = 0;
	if (R(RC0_CTRL + 0x18) & 1)
		R(RC0_CRP + 0x04) = 0x356;
	install_handler(&ebase, &status);
	SAVE[4] = 0;
	{
		u32 a[2] = { 0xc0de000f, 0xc0de000c };
		u32 v[2] = { ebase, status };

		frame(10, a, 2, v);
	}
	frame(11, err_regs, sizeof(err_regs) / 4, 0);
	mdelay(100);

#ifdef RETRY
	for (i = 0; i < 3000 && !(R(RC0_CTRL + 0x18) & 1); i++)
		mdelay(1);
	mdelay(200);
#endif
	for (i = 0; i < 4; i++)
		cfg_val[i] = (R(RC0_CTRL + 0x18) & 1) ? R(cfg_addr[i]) : 0xdead0000;
	r = 0;
	for (;;) {
		frame(6 + r, cfg_addr, 4, cfg_val);
		r = 1;
		delay(40000000);
	}
	return 0;
}
