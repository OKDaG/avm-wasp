// SPDX-License-Identifier: GPL-2.0-only
/*
 * u6: print IPv6 UDP payloads seen on an interface (raw AF_PACKET socket, no
 * listening port, no firewall rule) and optionally send one UDP datagram
 * first, e.g. a query to a link-local service.
 * Usage: u6 ifname port|0 seconds [dst6 dport payload]
 * Port 0 prints every UDP datagram with "[src_port>dst_port]" in front.
 */
#include <arpa/inet.h>
#include <linux/if_packet.h>
#include <net/ethernet.h>
#include <net/if.h>
#include <netinet/in.h>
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
	int port = argc > 2 ? atoi(argv[2]) : 0;
	int secs = argc > 3 ? atoi(argv[3]) : 60;
	struct sockaddr_ll sll = { 0 };
	struct timeval tv = { 1, 0 };
	unsigned char b[4096];
	time_t end = time(NULL) + secs;
	int s, n, sp, dp;

	s = socket(AF_PACKET, SOCK_DGRAM, htons(ETH_P_IPV6));
	if (s < 0) {
		perror("socket");
		return 1;
	}
	sll.sll_family = AF_PACKET;
	sll.sll_protocol = htons(ETH_P_IPV6);
	sll.sll_ifindex = if_nametoindex(ifn);
	if (!sll.sll_ifindex || bind(s, (struct sockaddr *)&sll, sizeof(sll)) < 0) {
		perror("bind");
		return 1;
	}
	setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

	if (argc > 6) {
		struct sockaddr_in6 d = { 0 };
		int u = socket(AF_INET6, SOCK_DGRAM, 0);

		d.sin6_family = AF_INET6;
		d.sin6_port = htons(atoi(argv[5]));
		d.sin6_scope_id = sll.sll_ifindex;
		if (u < 0 || inet_pton(AF_INET6, argv[4], &d.sin6_addr) != 1 ||
		    sendto(u, argv[6], strlen(argv[6]), 0,
			   (struct sockaddr *)&d, sizeof(d)) < 0)
			perror("send");
		close(u);
	}

	while (time(NULL) < end) {
		n = recv(s, b, sizeof(b) - 1, 0);
		/* fixed header only; next header must be UDP */
		if (n < 48 || (b[0] >> 4) != 6 || b[6] != 17)
			continue;
		sp = (b[40] << 8) | b[41];
		dp = (b[42] << 8) | b[43];
		if (port && dp != port)
			continue;
		b[n] = 0;
		if (!port)
			printf("[%d>%d] ", sp, dp);
		fwrite(b + 48, 1, n - 48, stdout);
		if (n > 48 && b[n - 1] != '\n')
			putchar('\n');
		fflush(stdout);
	}
	return 0;
}
