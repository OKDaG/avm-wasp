// SPDX-License-Identifier: GPL-2.0-only
/*
 * AVM WASP boot driver
 *
 * Some Lantiq VR9 based AVM FRITZ!Box boards (3390, 3490, 5490, 5491, 7490)
 * carry a second, memory-only SoC (QCA9558/AR9344, "WASP", Wireless Assist)
 * with the wifi radios on it. It shares nothing with the Lantiq host and has
 * no flash. It is reached over the GSWIP MDIO bus (to load a small network
 * boot firmware) and over a gigabit link to a GSWIP port (to load a Linux
 * initramfs image with raw ethernet frames once that firmware runs).
 *
 * Copyright (c) 2019-2020 Andreas Böhler
 * Copyright (c) 2021-2022 Daniel Kestrel
 *
 * Standalone version for kernels without the remoteproc framework
 * (OpenWrt 25.12, Linux 6.12): OKDaG, 2026. The boot protocol is
 * unchanged from the remoteproc driver; start and stop are a sysfs
 * attribute instead of the remoteproc state file.
 *
 * Usage:
 *   echo start > /sys/bus/platform/devices/<node>/state
 *   echo stop  > /sys/bus/platform/devices/<node>/state
 *   cat /sys/bus/platform/devices/<node>/state  (offline|booting|running|error)
 */

#include <linux/delay.h>
#include <linux/etherdevice.h>
#include <linux/firmware.h>
#include <linux/gpio/consumer.h>
#include <linux/if_bridge.h>
#include <linux/if_ether.h>
#include <linux/if_packet.h>
#include <linux/io.h>
#include <linux/iopoll.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/netdevice.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/of_mdio.h>
#include <linux/phy.h>
#include <linux/platform_device.h>
#include <linux/timekeeping.h>
#include <linux/unaligned.h>
#include <net/sock.h>

#define WASP_CHUNK_SIZE			14
#define WASP_ADDR			0x07
#define WASP_TIMEOUT_COUNT		1000
#define WASP_WAIT_TIMEOUT_COUNT		20
#define WASP_CHECK_LEN_DIVBY4_MASK	0x3

#define WASP_WAIT_SLEEP_US_LOW		50000
#define WASP_WAIT_SLEEP_US		100000
#define WASP_POLL_SLEEP_US		200

/*
 * GSWIP (Lantiq VR9 switch) registers, as 32-bit word offsets the way
 * drivers/net/dsa/lantiq_gswip.h counts them (Linux 6.12)
 */
#define GSWIP_VERSION			0x013
#define  GSWIP_VERSION_2_0		0x100
#define  GSWIP_VERSION_2_1		0x021
#define GSWIP_PCE_DEFPVID(p)		(0x486 + ((p) * 0xA))
#define GSWIP_MAX_PORTS			7

#define WASP_RESP_OK			0x0002
#define WASP_RESP_READY_TO_START	0x0202

#define WASP_CMD_SET_PARAMS		0x0c01
#define WASP_CMD_SET_CHECKSUM_3390	0x0801
#define WASP_CMD_SET_CHECKSUM_X490	0x0401
#define WASP_CMD_SET_DATA		0x0e01
#define WASP_CMD_START_FIRMWARE_3390	0x0201
#define WASP_CMD_START_FIRMWARE_X490	0x0001
#define WASP_CMD_START_FIRMWARE2_X490	0x0101

#define ETH_TYPE_ATH_ECPS_FRAME		0x88bd
#define ETH_BUF_SIZE			1056
#define ETH_SEND_LOOP_TIMEOUT_SECS	60
#define ETH_MAX_DATA_SIZE		1028
#define ETH_DATA_SIZE			1024
#define ETH_WASP_PACKET_ID		0x1200
#define ETH_SOCK_TIMEOUT_SECS		10

#define CMD_FIRMWARE_DATA		0x0104
#define CMD_START_FIRMWARE		0xd400

#define RESP_DISCOVER			0x0000
#define RESP_OK				0x0100
#define RESP_STARTING			0x0200
#define RESP_ERROR			0x0300

/* Load address of the image on the WASP; also its entry point. */
static u32 m_load_addr = 0x81a00000;
static const u32 m_start_and_exec_addr = 0xbd003000;

static const char mac_data[WASP_CHUNK_SIZE] = {0xaa, 0xaa, 0xaa, 0xaa, 0xaa,
		0xaa, 0x04, 0x20, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00};

enum wasp_model {
	MODEL_3390,
	MODEL_X490,
};

enum wasp_state {
	WASP_OFFLINE,
	WASP_BOOTING,
	WASP_RUNNING,
	WASP_ERROR,
};

static const char * const wasp_state_names[] = {
	[WASP_OFFLINE]	= "offline",
	[WASP_BOOTING]	= "booting",
	[WASP_RUNNING]	= "running",
	[WASP_ERROR]	= "error",
};

/*
 * On-wire layout of the boot protocol frames. The fields are in the host's
 * byte order, which on these big endian boards is network order.
 */
struct wasp_packet {
	struct ethhdr eh;
	struct __packed {
		u16	packet_start;
		u8	pad_one[5];
		u16	command;
		u16	response;
		u16	counter;
		u8	pad_two;
	} hdr;
	u8	payload[ETH_MAX_DATA_SIZE];
} __packed;

static char *netboot = "avm-wasp/netboot.fw";
module_param(netboot, charp, 0444);
MODULE_PARM_DESC(netboot,
		 "Filename of the network boot firmware for WASP");

static char *image = "avm-wasp/wasp-image.bin";
module_param(image, charp, 0444);
MODULE_PARM_DESC(image,
		 "Filename of the linux image to be loaded to WASP");

static uint load_addr = 0x81a00000;
module_param(load_addr, uint, 0644);
MODULE_PARM_DESC(load_addr,
		 "Load and start address of the stage 2 image on the WASP");

static uint power_mode;
module_param(power_mode, uint, 0444);
MODULE_PARM_DESC(power_mode,
		 "Debug: power gpio 0 = drive high (default), 1 = leave as input, 2 = drive low");

static bool avm_timing;
module_param(avm_timing, bool, 0644);
MODULE_PARM_DESC(avm_timing,
		 "Debug: reset pulse 100 ms, then wait 500 ms (vendor timing)");

static bool auto_boot;
module_param(auto_boot, bool, 0444);
MODULE_PARM_DESC(auto_boot,
		 "Boot the WASP at probe time (the link interface must be up)");

/**
 * struct avm_wasp - driver private data
 * @pdev: platform device
 * @model: board family, selects the command variants
 * @fw_blob: network boot firmware while it is sent
 * @linux_blob: initramfs image while it is sent
 * @mdio_np: device node of the GSWIP MDIO bus
 * @mdio_bus: MDIO bus while the network boot firmware is sent
 * @power_gpio: WASP power
 * @reset_gpio: WASP reset
 * @loader_port: name of the network interface the WASP is connected to
 * @lock: serialises start and stop
 * @state: enum wasp_state
 * @buffer: frame buffer for the image transfer
 */
struct avm_wasp {
	struct platform_device *pdev;
	enum wasp_model model;
	const struct firmware *fw_blob, *linux_blob;
	struct device_node *mdio_np;
	struct mii_bus *mdio_bus;
	struct gpio_desc *power_gpio, *reset_gpio;
	const char *loader_port;
	struct mutex lock;
	enum wasp_state state;
	char buffer[ETH_BUF_SIZE];
};

/*
 * MDIO registers are 16 bit wide: write a 32 bit value to two registers,
 * high half first, the second register two addresses up.
 */
static int avm_wasp_netboot_mdio_write_u32_split(struct avm_wasp *avmwasp,
						 u32 mdio_reg, const u32 value)
{
	struct device *dev = &avmwasp->pdev->dev;
	int ret;

	ret = mdiobus_write(avmwasp->mdio_bus, WASP_ADDR, mdio_reg,
			    ((value & 0xffff0000) >> 16));
	if (ret < 0)
		goto err;

	ret = mdiobus_write(avmwasp->mdio_bus, WASP_ADDR, mdio_reg + 2,
			    (value & 0x0000ffff));
	if (ret < 0)
		goto err;

	return 0;
err:
	dev_err(dev, "mdio split write failed\n");
	return ret;
}

/*
 * Poll the WASP status register until it reads checkval. One function so
 * that read_poll_timeout() is expanded once only.
 */
static int avm_wasp_read_poll_timeout(struct avm_wasp *avmwasp,
				      u32 udelay, u32 utimeout, u32 checkval)
{
	int val;

	return read_poll_timeout(mdiobus_read, val,
				 (val == checkval), udelay, utimeout, false,
				 avmwasp->mdio_bus, WASP_ADDR, 0x0);
}

static int avm_wasp_netboot_write_header(struct avm_wasp *avmwasp,
					 const u32 start_exec_addr,
					 const u32 len)
{
	struct device *dev = &avmwasp->pdev->dev;
	int ret;

	ret = avm_wasp_netboot_mdio_write_u32_split(avmwasp, 0x2,
						    start_exec_addr);
	if (ret < 0)
		goto err;

	ret = avm_wasp_netboot_mdio_write_u32_split(avmwasp, 0x6, len);
	if (ret < 0)
		goto err;

	ret = avm_wasp_netboot_mdio_write_u32_split(avmwasp, 0xA,
						    start_exec_addr);
	if (ret < 0)
		goto err;

	ret = mdiobus_write(avmwasp->mdio_bus, WASP_ADDR, 0x0,
			    WASP_CMD_SET_PARAMS);
	if (ret < 0)
		goto err;

	ret = avm_wasp_read_poll_timeout(avmwasp, WASP_POLL_SLEEP_US,
					 WASP_TIMEOUT_COUNT * WASP_POLL_SLEEP_US,
					 WASP_RESP_OK);
	if (ret < 0)
		goto err;

	return 0;
err:
	dev_err(dev, "mdio write for header failed\n");
	return ret;
}

static int avm_wasp_netboot_write_checksum(struct avm_wasp *avmwasp,
					   const u32 checksum)
{
	struct device *dev = &avmwasp->pdev->dev;
	int ret;

	ret = avm_wasp_netboot_mdio_write_u32_split(avmwasp, 0x2, checksum);
	if (ret < 0)
		goto err;

	if (avmwasp->model == MODEL_3390) {
		ret = avm_wasp_netboot_mdio_write_u32_split(avmwasp, 0x6, 0x0000);
		if (ret < 0)
			goto err;

		ret = mdiobus_write(avmwasp->mdio_bus, WASP_ADDR, 0x0,
				    WASP_CMD_SET_CHECKSUM_3390);
	} else {
		ret = mdiobus_write(avmwasp->mdio_bus, WASP_ADDR, 0x0,
				    WASP_CMD_SET_CHECKSUM_X490);
	}
	if (ret < 0)
		goto err;

	ret = avm_wasp_read_poll_timeout(avmwasp, WASP_POLL_SLEEP_US,
					 WASP_TIMEOUT_COUNT * WASP_POLL_SLEEP_US,
					 WASP_RESP_OK);
	if (ret < 0)
		goto err;

	return 0;
err:
	dev_err(dev, "mdio write for checksum failed\n");
	return ret;
}

/* Write up to 14 bytes into the seven data registers and commit them. */
static int avm_wasp_netboot_write_chunk(struct avm_wasp *avmwasp,
					const u8 *data, size_t len)
{
	struct device *dev = &avmwasp->pdev->dev;
	int ret = 0;
	size_t i;

	if (len > WASP_CHUNK_SIZE || !data)
		return -EFAULT;

	for (i = 0; i < len && ret >= 0; i += 2)
		ret = mdiobus_write(avmwasp->mdio_bus, WASP_ADDR, i + 2,
				    get_unaligned_be16(data + i));
	if (ret < 0)
		goto err;

	ret = mdiobus_write(avmwasp->mdio_bus, WASP_ADDR, 0x0, WASP_CMD_SET_DATA);
	if (ret < 0)
		goto err;

	ret = avm_wasp_read_poll_timeout(avmwasp, WASP_POLL_SLEEP_US,
					 WASP_TIMEOUT_COUNT * WASP_POLL_SLEEP_US,
					 WASP_RESP_OK);
	if (ret < 0)
		goto err;

	return 0;
err:
	dev_err(dev, "mdio write for data chunk failed\n");
	return ret;
}

static u32 avm_wasp_netboot_calc_checksum(struct avm_wasp *avmwasp)
{
	u32 checksum = U32_MAX, count = U32_MAX;
	const u8 *p_firmware, *p_firmware_end;

	p_firmware = avmwasp->fw_blob->data;
	p_firmware_end = p_firmware + avmwasp->fw_blob->size;

	while (p_firmware < p_firmware_end) {
		checksum -= get_unaligned_be32(p_firmware);
		count++;
		p_firmware += 4;
	}

	return checksum - count;
}

/*
 * Send header, checksum and the network boot firmware in 14 byte chunks
 * over MDIO, then start it.
 */
static int avm_wasp_netboot_load_firmware(struct avm_wasp *avmwasp)
{
	struct device *dev = &avmwasp->pdev->dev;
	struct mii_bus *mdio_bus = avmwasp->mdio_bus;
	const u8 *p_firmware, *p_firmware_end;
	int regval, regval2, ret, cont = 1;
	u32 checksum, left;

	ret = avm_wasp_read_poll_timeout(avmwasp, WASP_WAIT_SLEEP_US,
					 WASP_WAIT_TIMEOUT_COUNT *
					 WASP_WAIT_SLEEP_US, WASP_RESP_OK);
	if (ret) {
		dev_err(dev, "error WASP processor not in ready status\n");
		return -ENODEV;
	}

	p_firmware = avmwasp->fw_blob->data;
	p_firmware_end = p_firmware + avmwasp->fw_blob->size;

	if ((avmwasp->fw_blob->size & WASP_CHECK_LEN_DIVBY4_MASK) ||
	    avmwasp->fw_blob->size > U16_MAX) {
		dev_err(dev, "error network boot firmware size\n");
		return -EFAULT;
	}

	ret = avm_wasp_netboot_write_header(avmwasp, m_start_and_exec_addr,
					    avmwasp->fw_blob->size);
	if (ret < 0)
		return ret;

	checksum = avm_wasp_netboot_calc_checksum(avmwasp);
	ret = avm_wasp_netboot_write_checksum(avmwasp, checksum);
	if (ret < 0)
		return ret;

	while (p_firmware < p_firmware_end) {
		left = p_firmware_end - p_firmware;
		if (left > WASP_CHUNK_SIZE)
			left = WASP_CHUNK_SIZE;
		ret = avm_wasp_netboot_write_chunk(avmwasp, p_firmware, left);
		if (ret < 0)
			return ret;

		p_firmware += left;
	}

	usleep_range(WASP_WAIT_SLEEP_US_LOW, WASP_WAIT_SLEEP_US);

	if (avmwasp->model == MODEL_3390)
		ret = mdiobus_write(mdio_bus, WASP_ADDR, 0x0,
				    WASP_CMD_START_FIRMWARE_3390);
	else
		ret = mdiobus_write(mdio_bus, WASP_ADDR, 0x0,
				    WASP_CMD_START_FIRMWARE_X490);
	if (ret < 0) {
		dev_err(dev, "writing command failed\n");
		return ret;
	}

	usleep_range(WASP_WAIT_SLEEP_US_LOW, WASP_WAIT_SLEEP_US);

	ret = avm_wasp_read_poll_timeout(avmwasp, WASP_WAIT_SLEEP_US,
					 WASP_WAIT_TIMEOUT_COUNT *
					 WASP_WAIT_SLEEP_US,
					 WASP_RESP_READY_TO_START);
	if (ret) {
		dev_err(dev, "timed out waiting for WASP ready to start\n");
		return ret;
	}

	if (avmwasp->model == MODEL_3390)
		ret = mdiobus_write(mdio_bus, WASP_ADDR, 0x0,
				    WASP_CMD_START_FIRMWARE_3390);
	else
		ret = mdiobus_write(mdio_bus, WASP_ADDR, 0x0,
				    WASP_CMD_SET_CHECKSUM_X490);
	if (ret < 0) {
		dev_err(dev, "writing command failed\n");
		return ret;
	}

	usleep_range(WASP_WAIT_SLEEP_US_LOW, WASP_WAIT_SLEEP_US);

	if (avmwasp->model == MODEL_3390) {
		ret = avm_wasp_read_poll_timeout(avmwasp, WASP_WAIT_SLEEP_US,
						 WASP_WAIT_TIMEOUT_COUNT *
						 WASP_WAIT_SLEEP_US * 10,
						 WASP_RESP_OK);
		if (ret) {
			dev_err(dev, "timed out waiting for WASP OK\n");
			return ret;
		}
		if (avm_wasp_netboot_write_chunk(avmwasp, mac_data,
						 ARRAY_SIZE(mac_data)) < 0) {
			dev_err(dev, "error sending MAC address\n");
			return -EFAULT;
		}
		return 0;
	}

	while (cont) {
		ret = avm_wasp_read_poll_timeout(avmwasp,
						 WASP_WAIT_SLEEP_US,
						 WASP_WAIT_TIMEOUT_COUNT *
						 WASP_WAIT_SLEEP_US,
						 WASP_RESP_OK);
		if (ret) {
			dev_err(dev, "timed out waiting for WASP OK\n");
			return ret;
		}
		regval = mdiobus_read(mdio_bus, WASP_ADDR, 0x2);
		if (regval < 0) {
			dev_err(dev, "mdio read failed\n");
			return regval;
		}
		regval2 = mdiobus_read(mdio_bus, WASP_ADDR, 0x4);
		if (regval2 < 0) {
			dev_err(dev, "mdio read failed\n");
			return regval2;
		}
		ret = mdiobus_write(mdio_bus, WASP_ADDR, 0x0,
				    WASP_CMD_SET_CHECKSUM_X490);
		if (ret < 0) {
			dev_err(dev, "writing command failed\n");
			return ret;
		}

		if (regval == 0 && regval2 != 0)
			cont = regval2;
		else
			cont--;
	}

	ret = avm_wasp_read_poll_timeout(avmwasp,
					 WASP_POLL_SLEEP_US,
					 WASP_TIMEOUT_COUNT *
					 WASP_POLL_SLEEP_US,
					 WASP_RESP_OK);
	if (ret) {
		dev_err(dev, "error waiting for checksum OK response\n");
		return ret;
	}

	ret = mdiobus_write(mdio_bus, WASP_ADDR, 0x2, 0x00);
	if (ret < 0) {
		dev_err(dev, "mdio write failed\n");
		return ret;
	}
	ret = mdiobus_write(mdio_bus, WASP_ADDR, 0x0,
			    WASP_CMD_START_FIRMWARE2_X490);
	if (ret < 0) {
		dev_err(dev, "writing command failed\n");
		return ret;
	}

	regval = mdiobus_read(mdio_bus, WASP_ADDR, 0x0);
	if (regval != WASP_RESP_OK) {
		dev_err(dev, "error starting WASP network boot: 0x%x\n",
			regval);
		return -EFAULT;
	}

	return 0;
}

/*
 * Keep the switch from forwarding between the WASP's port and the LAN ports.
 *
 * The WASP's port is a standalone DSA port (management untagged, the wifi
 * clients on VLAN 5, bridged by the host in software). For a standalone
 * port the GSWIP driver of Linux 6.12 writes an isolating VLAN entry (index
 * port + 1: the port and the CPU port only, a FID of its own) but leaves
 * the port's default VLAN index (PCE_DEFPVID) at 0, so on GSWIP 2.0/2.1 the
 * port is still classified into the forwarding domain of the bridged LAN
 * ports. The switch then sends frames between the WASP and a LAN port
 * directly, past the host and without the VLAN 5 tag the other side
 * expects, and they are lost: wifi clients get a few hundred kbit/s.
 * Pointing the port at its own entry gives it the isolation the driver
 * meant it to have. Only for a standalone port still at index 0 (a bridged
 * port is the driver's business), and only on GSWIP 2.0/2.1, where the
 * register is an index (2.2 and later hold a VID there).
 */
static void avm_wasp_isolate_port(struct avm_wasp *avmwasp,
				  struct net_device *netdev)
{
	struct device *dev = &avmwasp->pdev->dev;
	struct device_node *port_np = netdev->dev.of_node;
	struct device_node *ports_np, *switch_np;
	void __iomem *base, *reg;
	struct resource res;
	u32 port, version;

	if (!port_np || netif_is_bridge_port(netdev) ||
	    of_property_read_u32(port_np, "reg", &port) ||
	    port >= GSWIP_MAX_PORTS)
		return;

	ports_np = of_get_parent(port_np);
	switch_np = ports_np ? of_get_parent(ports_np) : NULL;
	of_node_put(ports_np);
	if (!switch_np)
		return;
	if (!of_device_is_compatible(switch_np, "lantiq,xrx200-gswip") ||
	    of_address_to_resource(switch_np, 0, &res) ||
	    resource_size(&res) < (GSWIP_PCE_DEFPVID(port) + 1) * 4)
		goto out;

	base = ioremap(res.start, resource_size(&res));
	if (!base)
		goto out;

	version = __raw_readl(base + GSWIP_VERSION * 4) & 0xffff;
	reg = base + GSWIP_PCE_DEFPVID(port) * 4;
	if ((version == GSWIP_VERSION_2_0 || version == GSWIP_VERSION_2_1) &&
	    __raw_readl(reg) == 0) {
		__raw_writel(port + 1, reg);
		dev_info(dev, "switch port %u isolated (default VLAN index %u)\n",
			 port, port + 1);
	}
	iounmap(base);
out:
	of_node_put(switch_np);
}

/*
 * Send the initramfs image with raw ethernet frames once the network boot
 * firmware runs: it announces itself with a discover frame and acknowledges
 * every data frame. The first frame carries the load address in front of
 * the data, the last one the start address behind it.
 */
static int avm_wasp_load_initramfs_image(struct avm_wasp *avmwasp)
{
	struct wasp_packet *packet = (struct wasp_packet *)avmwasp->buffer;
	struct device *dev = &avmwasp->pdev->dev;
	const u8 *p_firmware, *p_firmware_end;
	struct sockaddr_ll send_socket_address = { };
	u32 num_chunks = 0, chunk_counter = 0;
	struct msghdr socket_msghdr = { };
	struct msghdr recv_msghdr = { };
	time64_t start_time, current_time;
	u8 wasp_mac[ETH_ALEN] = { };
	u8 own_mac[ETH_ALEN];
	struct socket *wasp_socket;
	struct net_device *netdev;
	struct kvec socket_kvec;
	unsigned int flags;
	bool done = false;
	int ret;

	p_firmware = avmwasp->linux_blob->data;
	p_firmware_end = p_firmware + avmwasp->linux_blob->size;

	netdev = dev_get_by_name(&init_net, avmwasp->loader_port);
	if (!netdev) {
		dev_err(dev, "net device %s not found\n", avmwasp->loader_port);
		return -ENODEV;
	}
	avm_wasp_isolate_port(avmwasp, netdev);
	flags = dev_get_flags(netdev);
	ether_addr_copy(own_mac, netdev->dev_addr);
	send_socket_address.sll_ifindex = netdev->ifindex;
	dev_put(netdev);

	if (!((flags & IFF_UP) && (flags & IFF_RUNNING))) {
		dev_err(dev, "wasp interface %s is down\n", avmwasp->loader_port);
		return -EAGAIN;
	}

	ret = sock_create_kern(&init_net, PF_PACKET, SOCK_RAW,
			       htons(ETH_TYPE_ATH_ECPS_FRAME), &wasp_socket);
	if (ret < 0) {
		dev_err(dev, "error opening raw socket: %d\n", ret);
		return ret;
	}
	wasp_socket->sk->sk_rcvtimeo = ETH_SOCK_TIMEOUT_SECS * HZ;
	wasp_socket->sk->sk_sndtimeo = ETH_SOCK_TIMEOUT_SECS * HZ;

	send_socket_address.sll_family = AF_PACKET;
	send_socket_address.sll_protocol = htons(ETH_TYPE_ATH_ECPS_FRAME);
	send_socket_address.sll_halen = ETH_ALEN;
	socket_msghdr.msg_name = &send_socket_address;
	socket_msghdr.msg_namelen = sizeof(send_socket_address);

	start_time = ktime_get_seconds();

	while (!done) {
		current_time = ktime_get_seconds();
		if ((current_time - start_time) > ETH_SEND_LOOP_TIMEOUT_SECS) {
			dev_err(dev, "waiting for packet from WASP timed out\n");
			ret = -ETIMEDOUT;
			goto out;
		}

		socket_kvec.iov_base = avmwasp->buffer;
		socket_kvec.iov_len = ETH_BUF_SIZE;
		/* separate header: recvmsg would overwrite the send address */
		ret = kernel_recvmsg(wasp_socket, &recv_msghdr, &socket_kvec,
				     1, ETH_BUF_SIZE, 0);
		if (ret < 0) {
			dev_err(dev, "error receiving any packet or timeout: %d\n",
				ret);
			goto out;
		}

		if (ret < (sizeof(struct ethhdr) + sizeof(packet->hdr))) {
			dev_err(dev, "packet too small, discard and continue\n");
			continue;
		}

		if (packet->eh.h_proto != htons(ETH_TYPE_ATH_ECPS_FRAME))
			continue;

		memcpy(wasp_mac, packet->eh.h_source, sizeof(wasp_mac));

		if (packet->hdr.packet_start != ETH_WASP_PACKET_ID)
			continue;

		switch (packet->hdr.response) {
		case RESP_DISCOVER:
			chunk_counter = 1;
			m_load_addr = load_addr;
			num_chunks = DIV_ROUND_UP(avmwasp->linux_blob->size,
						  ETH_DATA_SIZE);
			fallthrough;
		case RESP_OK:
			memcpy(packet->eh.h_dest, wasp_mac, sizeof(packet->eh.h_dest));
			packet->eh.h_proto = htons(ETH_TYPE_ATH_ECPS_FRAME);
			memcpy(packet->eh.h_source, own_mac,
			       sizeof(packet->eh.h_source));

			if (p_firmware < p_firmware_end) {
				size_t bytestosend, send_len;
				u32 data_offset = 0;

				if (chunk_counter == 1) {
					memcpy(packet->payload, &m_load_addr,
					       sizeof(m_load_addr));
					data_offset = sizeof(m_load_addr);
				}

				if ((p_firmware_end - p_firmware) >= ETH_DATA_SIZE)
					bytestosend = ETH_DATA_SIZE;
				else
					bytestosend = p_firmware_end - p_firmware;
				memcpy(&packet->payload[data_offset],
				       p_firmware, bytestosend);
				p_firmware = p_firmware + ETH_DATA_SIZE;

				packet->hdr.packet_start = ETH_WASP_PACKET_ID;
				if (chunk_counter == num_chunks) {
					packet->hdr.response = CMD_START_FIRMWARE;
					memcpy(&packet->payload
					       [data_offset + bytestosend],
					       &m_load_addr,
					       sizeof(m_load_addr));
					bytestosend += sizeof(m_load_addr);
				} else {
					packet->hdr.command = CMD_FIRMWARE_DATA;
				}
				packet->hdr.counter = (chunk_counter - 1) * 4;

				send_len = sizeof(struct ethhdr) +
					   sizeof(packet->hdr) + bytestosend +
					   data_offset;

				socket_kvec.iov_len = send_len;
				socket_kvec.iov_base = avmwasp->buffer;

				ret = kernel_sendmsg(wasp_socket, &socket_msghdr,
						     &socket_kvec, 1, send_len);
				if (ret < 0) {
					dev_err(dev, "error sending to WASP %d\n",
						ret);
					goto out;
				}

				chunk_counter++;
			}
			break;
		case RESP_ERROR:
			dev_err(dev, "received an WASP error packet (chunk %u of %u)\n",
				chunk_counter, num_chunks);
			ret = -EFAULT;
			goto out;
		case RESP_STARTING:
			done = true;
			ret = 0;
			break;
		default:
			dev_err(dev, "unknown packet, continue\n");
			break;
		}
	}

out:
	sock_release(wasp_socket);
	return ret;
}

static void avm_wasp_reset(struct avm_wasp *avmwasp)
{
	gpiod_set_value(avmwasp->reset_gpio, 0);
	if (avm_timing)
		msleep(100);
	else
		usleep_range(WASP_WAIT_SLEEP_US_LOW, WASP_WAIT_SLEEP_US);
	gpiod_set_value(avmwasp->reset_gpio, 1);
	if (avm_timing)
		msleep(500);
	else
		usleep_range(WASP_WAIT_SLEEP_US_LOW, WASP_WAIT_SLEEP_US);
}

/* Reset the WASP, then load and start the boot firmware and the image. */
static int avm_wasp_start(struct avm_wasp *avmwasp)
{
	struct device *dev = &avmwasp->pdev->dev;
	int ret;

	ret = request_firmware_direct(&avmwasp->fw_blob, netboot, dev);
	if (ret) {
		dev_err(dev, "could not load network boot firmware %s\n",
			netboot);
		return ret;
	}

	ret = request_firmware_direct(&avmwasp->linux_blob, image, dev);
	if (ret) {
		dev_err(dev, "could not load WASP image %s\n", image);
		goto err_release_fw;
	}

	avmwasp->mdio_bus = of_mdio_find_bus(avmwasp->mdio_np);
	if (!avmwasp->mdio_bus) {
		dev_err(dev, "mdio bus not found\n");
		ret = -ENODEV;
		goto err_release_image;
	}

	avm_wasp_reset(avmwasp);

	ret = avm_wasp_netboot_load_firmware(avmwasp);
	if (ret)
		goto err_put_bus;

	ret = avm_wasp_load_initramfs_image(avmwasp);

err_put_bus:
	put_device(&avmwasp->mdio_bus->dev);
	avmwasp->mdio_bus = NULL;
err_release_image:
	release_firmware(avmwasp->linux_blob);
	avmwasp->linux_blob = NULL;
err_release_fw:
	release_firmware(avmwasp->fw_blob);
	avmwasp->fw_blob = NULL;
	return ret;
}

static ssize_t state_show(struct device *dev, struct device_attribute *attr,
			  char *buf)
{
	struct avm_wasp *avmwasp = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%s\n", wasp_state_names[READ_ONCE(avmwasp->state)]);
}

static ssize_t state_store(struct device *dev, struct device_attribute *attr,
			   const char *buf, size_t count)
{
	struct avm_wasp *avmwasp = dev_get_drvdata(dev);
	int ret = 0;

	mutex_lock(&avmwasp->lock);
	if (sysfs_streq(buf, "start")) {
		if (avmwasp->state == WASP_RUNNING) {
			ret = -EBUSY;
		} else {
			WRITE_ONCE(avmwasp->state, WASP_BOOTING);
			ret = avm_wasp_start(avmwasp);
			WRITE_ONCE(avmwasp->state,
				   ret ? WASP_ERROR : WASP_RUNNING);
			if (!ret)
				dev_info(dev, "WASP started\n");
		}
	} else if (sysfs_streq(buf, "netboot")) {
		/* diagnostics: stage 1 only, the WASP then waits for an image */
		ret = request_firmware_direct(&avmwasp->fw_blob, netboot, dev);
		if (!ret) {
			avmwasp->mdio_bus = of_mdio_find_bus(avmwasp->mdio_np);
			if (avmwasp->mdio_bus) {
				avm_wasp_reset(avmwasp);
				ret = avm_wasp_netboot_load_firmware(avmwasp);
				put_device(&avmwasp->mdio_bus->dev);
				avmwasp->mdio_bus = NULL;
			} else {
				ret = -ENODEV;
			}
			release_firmware(avmwasp->fw_blob);
			avmwasp->fw_blob = NULL;
		}
		WRITE_ONCE(avmwasp->state, ret ? WASP_ERROR : WASP_OFFLINE);
		if (!ret)
			dev_info(dev, "network boot firmware started\n");
	} else if (sysfs_streq(buf, "stop")) {
		avm_wasp_reset(avmwasp);
		WRITE_ONCE(avmwasp->state, WASP_OFFLINE);
	} else {
		ret = -EINVAL;
	}
	mutex_unlock(&avmwasp->lock);

	return ret ? ret : count;
}
static DEVICE_ATTR_RW(state);

/*
 * Diagnostics: the WASP boot ROM's status register (MDIO address 7,
 * register 0). After "stop" (reset pulse) a WASP that is alive and waiting
 * for the network boot firmware reads 0x0002.
 */
static ssize_t mdio_status_show(struct device *dev,
				struct device_attribute *attr, char *buf)
{
	struct avm_wasp *avmwasp = dev_get_drvdata(dev);
	struct mii_bus *bus;
	int val;

	mutex_lock(&avmwasp->lock);
	bus = of_mdio_find_bus(avmwasp->mdio_np);
	if (!bus) {
		mutex_unlock(&avmwasp->lock);
		return -ENODEV;
	}
	val = mdiobus_read(bus, WASP_ADDR, 0x0);
	put_device(&bus->dev);
	mutex_unlock(&avmwasp->lock);

	if (val < 0)
		return val;
	return sysfs_emit(buf, "0x%04x\n", val);
}
static DEVICE_ATTR_RO(mdio_status);

/* Diagnostics: all 32 registers of the WASP boot MDIO device, one per line. */
static ssize_t mdio_dump_show(struct device *dev,
			      struct device_attribute *attr, char *buf)
{
	struct avm_wasp *avmwasp = dev_get_drvdata(dev);
	struct mii_bus *bus;
	int reg, val, len = 0;

	mutex_lock(&avmwasp->lock);
	bus = of_mdio_find_bus(avmwasp->mdio_np);
	if (!bus) {
		mutex_unlock(&avmwasp->lock);
		return -ENODEV;
	}
	for (reg = 0; reg < 32; reg++) {
		val = mdiobus_read(bus, WASP_ADDR, reg);
		if (val < 0)
			len += sysfs_emit_at(buf, len, "%02d error %d\n", reg, val);
		else
			len += sysfs_emit_at(buf, len, "%02d 0x%04x\n", reg, val);
	}
	put_device(&bus->dev);
	mutex_unlock(&avmwasp->lock);
	return len;
}
static DEVICE_ATTR_RO(mdio_dump);

static struct attribute *avm_wasp_attrs[] = {
	&dev_attr_state.attr,
	&dev_attr_mdio_status.attr,
	&dev_attr_mdio_dump.attr,
	NULL
};
ATTRIBUTE_GROUPS(avm_wasp);

static int avm_wasp_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct device_node *np = dev->of_node;
	struct device_node *port_np;
	struct avm_wasp *avmwasp;
	const void *match_data;
	int ret;

	match_data = of_device_get_match_data(dev);
	if (!match_data)
		return dev_err_probe(dev, -ENODEV,
				     "model specific data is not defined\n");

	avmwasp = devm_kzalloc(dev, sizeof(*avmwasp), GFP_KERNEL);
	if (!avmwasp)
		return -ENOMEM;

	avmwasp->pdev = pdev;
	avmwasp->model = *(const enum wasp_model *)match_data;
	avmwasp->state = WASP_OFFLINE;
	mutex_init(&avmwasp->lock);

	avmwasp->mdio_np = of_parse_phandle(np, "mdio-device", 0);
	if (!avmwasp->mdio_np)
		return dev_err_probe(dev, -ENODEV, "no mdio-device given\n");

	port_np = of_parse_phandle(np, "link-interface", 0);
	if (!port_np) {
		ret = dev_err_probe(dev, -ENODEV, "no link-interface given\n");
		goto err_put_mdio;
	}
	ret = of_property_read_string(port_np, "label", &avmwasp->loader_port);
	of_node_put(port_np);
	if (ret) {
		dev_err_probe(dev, ret, "link-interface has no label\n");
		goto err_put_mdio;
	}

	avmwasp->power_gpio = devm_gpiod_get(dev, "power",
					     power_mode == 1 ? GPIOD_IN : GPIOD_OUT_LOW);
	if (IS_ERR(avmwasp->power_gpio)) {
		ret = dev_err_probe(dev, PTR_ERR(avmwasp->power_gpio),
				    "failed to get power gpio\n");
		goto err_put_mdio;
	}

	avmwasp->reset_gpio = devm_gpiod_get(dev, "reset", GPIOD_OUT_LOW);
	if (IS_ERR(avmwasp->reset_gpio)) {
		ret = dev_err_probe(dev, PTR_ERR(avmwasp->reset_gpio),
				    "failed to get reset gpio\n");
		goto err_put_mdio;
	}

	platform_set_drvdata(pdev, avmwasp);

	if (power_mode == 0)
		gpiod_set_value(avmwasp->power_gpio, 1);
	usleep_range(WASP_WAIT_SLEEP_US_LOW, WASP_WAIT_SLEEP_US);

	dev_info(dev, "WASP powered, link interface %s\n", avmwasp->loader_port);

	if (auto_boot) {
		mutex_lock(&avmwasp->lock);
		WRITE_ONCE(avmwasp->state, WASP_BOOTING);
		ret = avm_wasp_start(avmwasp);
		WRITE_ONCE(avmwasp->state, ret ? WASP_ERROR : WASP_RUNNING);
		mutex_unlock(&avmwasp->lock);
		if (ret)
			dev_warn(dev, "auto boot failed: %d\n", ret);
	}

	return 0;

err_put_mdio:
	of_node_put(avmwasp->mdio_np);
	return ret;
}

static void avm_wasp_remove(struct platform_device *pdev)
{
	struct avm_wasp *avmwasp = platform_get_drvdata(pdev);

	if (power_mode != 1)
		gpiod_set_value(avmwasp->power_gpio, 0);
	of_node_put(avmwasp->mdio_np);
}

static const enum wasp_model model_3390 = MODEL_3390;
static const enum wasp_model model_x490 = MODEL_X490;

static const struct of_device_id avm_wasp_of_match[] = {
	{ .compatible = "avm,fritzbox3390-wasp", .data = &model_3390 },
	{ .compatible = "avm,fritzbox3490-wasp", .data = &model_x490 },
	{ .compatible = "avm,fritzbox5490-wasp", .data = &model_x490 },
	{ .compatible = "avm,fritzbox5491-wasp", .data = &model_x490 },
	{ .compatible = "avm,fritzbox7490-wasp", .data = &model_x490 },
	{},
};
MODULE_DEVICE_TABLE(of, avm_wasp_of_match);

static struct platform_driver avm_wasp_driver = {
	.probe = avm_wasp_probe,
	.remove = avm_wasp_remove,
	.driver = {
		.name = "avm_wasp",
		.of_match_table = avm_wasp_of_match,
		.dev_groups = avm_wasp_groups,
	},
};
module_platform_driver(avm_wasp_driver);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("AVM WASP boot driver");
MODULE_AUTHOR("Daniel Kestrel <kestrelseventyfour@gmail.com>");
