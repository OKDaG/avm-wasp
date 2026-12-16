// SPDX-License-Identifier: GPL-2.0-only
/*
 * wasp_mon: bare-metal diagnostic program for the WASP (QCA9558) of the
 * FRITZ!Box x490, loaded as stage-2 image by the AVM netboot firmware
 * (load and start address 0x81a00000).
 *
 * It keeps the GE0 setup the netboot firmware left behind (that link to the
 * Lantiq works) and sends a raw Ethernet frame (ethertype 0x88b5) every
 * ~0.5 s with a dump of SoC registers: address/value pairs, big endian.
 * Receive it on the host with wrecv.
 *
 * Built with -DDUMP_BASE=<phys> -DDUMP_LEN=<bytes> it sends that RAM range
 * instead (ethertype 0x88b5, tag "WMEM", 1 KiB per frame, repeated),
 * e.g. the printk buffer of a Linux that just rebooted the chip.
 *
 * No BSS, no globals: everything lives on the stack or in rodata.
 */
typedef unsigned int u32;
typedef unsigned char u8;

#define KSEG1(a)	((volatile u32 *)(0xa0000000u | (a)))
#define R(a)		(*KSEG1(a))

#define GE0		0x19000000u
#define GE_TX_CTRL	0x180
#define GE_TX_DESC	0x184
#define GE_TX_STATUS	0x188

#define BUF_PHYS	0x01b00000u	/* frame buffer, accessed uncached */
#define DESC_PHYS	0x01b01000u	/* one TX descriptor */

#define DESC_EMPTY	(1u << 31)

__asm__(".section .text.start, \"ax\"\n"
	".globl _start\n"
	"_start:\n"
	"	li	$sp, 0x81bff000\n"
	"	j	main\n"
	"	nop\n"
	".previous\n");

struct range { u32 base; u32 count; };

static const struct range ranges[] = {
	{ 0x18050000, 19 },	/* PLL / clock control, ETH_XMII at +0x28 */
	{ 0x18070000, 1 },	/* ETH_CFG */
	{ 0x19000000, 24 },	/* GE0 MAC: CFG1 .. FIFO_CFG5 */
	{ 0x19000180, 8 },	/* GE0 DMA TX/RX ctrl, desc, status */
	{ 0x1a000000, 2 },	/* GE1 CFG1/CFG2 */
	{ 0x18040000, 1 },	/* GPIO_OE */
	{ 0x1804002c, 16 },	/* GPIO_OUT_FUNCTION0..5, GPIO_IN_ENABLE0..9 */
	{ 0x1804006c, 1 },	/* GPIO_FUNCTION */
	{ 0x18060008, 2 },	/* watchdog ctrl, timer */
	{ 0x1806001c, 1 },	/* RST_RESET */
	{ 0x180600b0, 1 },	/* RST_BOOTSTRAP */
	{ 0x180b8000, 10 },	/* boot MDIO slave */
	{ 0x18000000, 8 },	/* DDR controller config */
};

static void put32(volatile u8 *p, u32 v)
{
	p[0] = v >> 24;
	p[1] = v >> 16;
	p[2] = v >> 8;
	p[3] = v;
}

static void delay(u32 n)
{
	volatile u32 i;

	for (i = 0; i < n; i++)
		;
}

static void send(volatile u32 *desc, u32 len)
{
	u32 t;

	desc[0] = BUF_PHYS;
	desc[2] = DESC_PHYS;	/* next: itself, found empty after send */
	desc[3] = 0;
	desc[1] = len & 0xfff;	/* owned by DMA */
	R(GE0 + GE_TX_DESC) = DESC_PHYS;
	R(GE0 + GE_TX_CTRL) = 1;
	for (t = 0; t < 1000000 && !(desc[1] & DESC_EMPTY); t++)
		;
	desc[1] = DESC_EMPTY;
	R(GE0 + GE_TX_STATUS) = 1;
}

static void header(volatile u8 *buf, const char *tag, u32 seq)
{
	int i;

	for (i = 0; i < 6; i++)
		buf[i] = 0xff;
	buf[6] = 0x02; buf[7] = 0; buf[8] = 0; buf[9] = 0; buf[10] = 0; buf[11] = 1;
	buf[12] = 0x88; buf[13] = 0xb5;
	for (i = 0; i < 4; i++)
		buf[14 + i] = tag[i];
	put32(buf + 18, seq);
}

int main(void)
{
	volatile u8 *buf = (volatile u8 *)(0xa0000000u | BUF_PHYS);
	volatile u32 *desc = KSEG1(DESC_PHYS);
	u32 seq = 0, len, i, j;

	/* take over the TX DMA: stop it, point it at our descriptor */
	R(GE0 + GE_TX_CTRL) = 0;
	delay(100000);
	for (i = 0; i < 64 && (R(GE0 + GE_TX_STATUS) & 1); i++)
		R(GE0 + GE_TX_STATUS) = 1;	/* clear "packet sent" */

#ifdef DUMP_BASE
	for (;;) {
		volatile u8 *mem = (volatile u8 *)(0xa0000000u | DUMP_BASE);

		for (i = 0; i < DUMP_LEN; i += 1024) {
			header(buf, "WMEM", seq++);
			put32(buf + 22, DUMP_BASE);
			put32(buf + 26, DUMP_BASE + i);
			for (j = 0; j < 1024; j++)
				buf[30 + j] = mem[i + j];
			send(desc, 30 + 1024);
			delay(300000);
		}
		delay(40000000);
	}
#else
	for (;;) {
		header(buf, "WDBG", seq++);
		len = 22;
		for (i = 0; i < sizeof(ranges) / sizeof(ranges[0]); i++)
			for (j = 0; j < ranges[i].count; j++) {
				u32 a = ranges[i].base + 4 * j;

				put32(buf + len, a);
				put32(buf + len + 4, R(a));
				len += 8;
			}
		while (len < 60)
			buf[len++] = 0;
		send(desc, len);
		delay(40000000);
	}
#endif
	return 0;
}
