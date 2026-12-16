// SPDX-License-Identifier: GPL-2.0-only
/*
 * urecv: print UDP payloads (e.g. remote syslog from the WASP) seen on an
 * interface, via a raw AF_PACKET socket: no listening port, no firewall rule.
 * Usage: urecv [ifname] [udp_dst_port] [seconds]
 */
#include <arpa/inet.h>
#include <linux/if_packet.h>
#include <net/ethernet.h>
#include <net/if.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

int main(int argc, char **argv)
{
	const char *ifn = argc > 1 ? argv[1] : "lan-wasp";
	int port = argc > 2 ? atoi(argv[2]) : 514;
	int secs = argc > 3 ? atoi(argv[3]) : 60;
	struct sockaddr_ll sll = { 0 };
	struct timeval tv = { 1, 0 };
	unsigned char b[2048];
	time_t end = time(NULL) + secs;
	int s, n, ihl;

	s = socket(AF_PACKET, SOCK_DGRAM, htons(ETH_P_IP));
	if (s < 0) {
		perror("socket");
		return 1;
	}
	sll.sll_family = AF_PACKET;
	sll.sll_protocol = htons(ETH_P_IP);
	sll.sll_ifindex = if_nametoindex(ifn);
	if (!sll.sll_ifindex || bind(s, (struct sockaddr *)&sll, sizeof(sll)) < 0) {
		perror("bind");
		return 1;
	}
	setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

	while (time(NULL) < end) {
		n = recv(s, b, sizeof(b) - 1, 0);
		if (n < 28 || (b[0] >> 4) != 4 || b[9] != 17)
			continue;
		ihl = (b[0] & 0xf) * 4;
		if (n < ihl + 8 || ((b[ihl + 2] << 8) | b[ihl + 3]) != port)
			continue;
		b[n] = 0;
		printf("%s\n", (char *)b + ihl + 8);
		fflush(stdout);
	}
	return 0;
}
