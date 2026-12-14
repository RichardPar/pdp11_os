/* lwIP for netd: IPv4, TCP, UDP, raw ICMP, DHCP and DNS; no threads. */
#define NO_SYS 1
#define LWIP_SOCKET 0
#define LWIP_NETCONN 0
#define SYS_LIGHTWEIGHT_PROT 0
#define LWIP_NOASSERT 1
#define LWIP_IPV4 1
#define LWIP_IPV6 0
#define LWIP_ARP 1
#define LWIP_ETHERNET 1
#define LWIP_ICMP 1
#define LWIP_RAW 1
#define LWIP_UDP 1
#define LWIP_TCP 1
#define LWIP_DHCP 1
#define LWIP_ACD 0
#define LWIP_DHCP_DOES_ACD_CHECK 0
#define LWIP_AUTOIP 0
#define LWIP_IGMP 0
#define LWIP_DNS 1
#define DNS_TABLE_SIZE 4
#define DNS_MAX_NAME_LENGTH 64
#define DNS_MAX_SERVERS 2
#define IP_REASSEMBLY 0
#define IP_FRAG 0
#define LWIP_STATS 0
#define LWIP_HAVE_LOOPIF 1
#define LWIP_NETIF_LOOPBACK 1
#define LWIP_LOOPBACK_MAX_PBUFS 16
#define LWIP_NETIF_STATUS_CALLBACK 1
#define SO_REUSE 1
#define LWIP_TCP_KEEPALIVE 1
#define TCP_LISTEN_BACKLOG 1
#define MEM_ALIGNMENT 2
#define MEM_SIZE 20000
#define MEMP_NUM_PBUF 16
/* Received frames go to programs a pool buffer at a time, so buffers that hold
 * a whole frame, and full-sized segments, mean fewer trips for the same data. */
#define PBUF_POOL_SIZE 16
#define MEMP_NUM_RAW_PCB 4
#define MEMP_NUM_UDP_PCB 10
#define MEMP_NUM_TCP_PCB 16
#define MEMP_NUM_TCP_PCB_LISTEN 8
#define MEMP_NUM_TCP_SEG 24
#define TCP_MSS 1460
/* Enough in flight for a LAN: on an 11/73 under simh on a Rock Pi these gave 3-4%
 * more each way than 4 and 2; the heap holds what is sent until it is acked. */
#define TCP_WND (6 * TCP_MSS)
#define TCP_SND_BUF (4 * TCP_MSS)
#define CHECKSUM_GEN_IP 1
/* The Internet sum in assembler, 16 bits with adc: port/chksum.s */
unsigned short lwip_pdp11_chksum(const void *, int);
#define LWIP_CHKSUM lwip_pdp11_chksum
