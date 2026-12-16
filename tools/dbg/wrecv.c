// SPDX-License-Identifier: GPL-2.0-only
/*
 * wrecv: receive wasp_mon frames (ethertype 0x88b5) on the host side and
 * print them. Usage: wrecv [ifname] [seconds] [max_frames] [memfile]
 * "WMEM" frames (RAM dump) are written into memfile at (addr - base).
 */
#include <arpa/inet.h>
#include <linux/if_packet.h>
#include <net/ethernet.h>
#include <net/if.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#define ETH_P_WDBG 0x88b5

static unsigned int get32(const unsigned char *p)
{
	return (unsigned int)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3];
}

int main(int argc, char **argv)
{
	const char *ifn = argc > 1 ? argv[1] : "lan-wasp";
	int secs = argc > 2 ? atoi(argv[2]) : 30;
	int maxf = argc > 3 ? atoi(argv[3]) : 1;
	struct sockaddr_ll sll = { 0 };
	struct timeval tv = { 1, 0 };
	unsigned char b[2048];
	time_t end = time(NULL) + secs;
	int s, n, got = 0, i, fd = -1;

	if (argc > 4) {
		fd = open(argv[4], O_WRONLY | O_CREAT, 0644);
		if (fd < 0) {
			perror("open");
			return 1;
		}
	}

	s = socket(AF_PACKET, SOCK_RAW, htons(ETH_P_WDBG));
	if (s < 0) {
		perror("socket");
		return 1;
	}
	sll.sll_family = AF_PACKET;
	sll.sll_protocol = htons(ETH_P_WDBG);
	sll.sll_ifindex = if_nametoindex(ifn);
	if (!sll.sll_ifindex || bind(s, (struct sockaddr *)&sll, sizeof(sll)) < 0) {
		perror("bind");
		return 1;
	}
	setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

	while (time(NULL) < end && got < maxf) {
		n = recv(s, b, sizeof(b), 0);
		if (n >= 30 + 1024 && !memcmp(b + 14, "WMEM", 4)) {
			if (fd >= 0)
				pwrite(fd, b + 30, 1024, get32(b + 26) - get32(b + 22));
			got++;
			continue;
		}
		if (n < 22 || memcmp(b + 14, "WDBG", 4))
			continue;
		got++;
		printf("frame seq=%u len=%d\n", get32(b + 18), n);
		for (i = 22; i + 8 <= n; i += 8) {
			unsigned int a = get32(b + i);

			if (!a)
				break;
			printf("%08x %08x\n", a, get32(b + i + 4));
		}
		fflush(stdout);
	}
	if (fd >= 0)
		printf("%d WMEM frames\n", got);
	if (!got)
		printf("no frame in %d s\n", secs);
	return got ? 0 : 2;
}
