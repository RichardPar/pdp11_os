/* ARP, IPv4 and ICMP echo in user programs: lib/libc/ip.c */
#ifndef IP_H
#define IP_H
#include <libc.h>
extern int ipanswer;		/* answer echo requests (netd, ping -l) */
extern unsigned char ipmac[6], ipaddr[4], ipmask[4], ipgw[4], ipbuf[1600];
int ipopen(void);			/* prints its own errors */
int ipparse(const char *, unsigned char *);
unsigned ipsum(const unsigned char *, unsigned n, unsigned long start);
int iprecv(int secs);
int ipsend(const unsigned char *to, int proto, const void *data, unsigned n);
#endif
