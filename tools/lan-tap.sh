#!/bin/sh
# Put the simulated PDP-11 on this machine's LAN, by way of a TAP device.
#
#   sudo tools/lan-tap.sh up [ADDRESS]    default ADDRESS 192.168.10.211
#   sudo tools/lan-tap.sh down
#
# Works over Wi-Fi, where bridging does not (an access point drops frames
# from any MAC address but the client's own): this machine routes for the
# PDP-11 instead.  It answers ARP for ADDRESS on the LAN (proxy ARP) and sends
# its packets to tap0; on tap0 it answers ARP for the rest of the LAN.  So the
# rest of the LAN sees the PDP-11 as one more machine at ADDRESS.  ADDRESS must
# be free and outside the router's DHCP pool; the router's DHCP cannot reach
# the PDP-11, so it is set by hand (the script prints how).
#
# "up" makes tap0 for the user running sudo, so simh needs no root; then run
# `make lan`.  "down" puts everything back as it found it.
set -e

ADDR=${2:-192.168.10.211}
TAP=tap0
STATE=/run/pdp11-lan-tap
USR=${SUDO_USER:-$(id -un)}

[ "$(id -u)" = 0 ] || { echo "run it with sudo" >&2; exit 1; }

# The LAN: the interface and gateway of the default route.
set -- $(ip -4 route show default | head -1)
GW=$3
IF=$5
[ -n "$IF" ] || { echo "lan-tap: no default route" >&2; exit 1; }

ufw_active() { command -v ufw >/dev/null && ufw status | grep -q '^Status: active'; }

case "$1" in
up)
	if ping -c 1 -W 1 "$ADDR" >/dev/null 2>&1; then
		echo "lan-tap: $ADDR answers already; choose a free address" >&2
		exit 1
	fi
	[ -e $STATE ] || {
		echo "FWD=$(cat /proc/sys/net/ipv4/ip_forward)"
		echo "PARP=$(cat /proc/sys/net/ipv4/conf/$IF/proxy_arp)"
		echo "IF=$IF"
	} > $STATE
	ip link show $TAP >/dev/null 2>&1 || ip tuntap add dev $TAP mode tap user "$USR"
	ip link set $TAP up
	ip route replace "$ADDR"/32 dev $TAP
	echo "ADDR=$ADDR" >> $STATE
	sysctl -qw net.ipv4.ip_forward=1
	sysctl -qw net.ipv4.conf.$IF.proxy_arp=1
	sysctl -qw net.ipv4.conf.$TAP.proxy_arp=1
	if ufw_active; then
		ufw route allow in on $TAP >/dev/null
		ufw route allow out on $TAP >/dev/null
		echo "UFW=1" >> $STATE
	fi
	MASK=$(ip -4 -o addr show dev "$IF" | awk '{split($4, a, "/"); print a[2]; exit}')
	MASK=$(awk -v n="$MASK" 'BEGIN { for (i = 0; i < 4; i++) { b = n >= 8 ? 8 : n < 0 ? 0 : n; n -= 8;
		printf "%s%d", i ? "." : "", 256 - 2 ^ (8 - b) } }')
	DNS=$(resolvectl dns "$IF" 2>/dev/null | awk '{for (i = 1; i <= NF; i++) if ($i ~ /^[0-9]+\.[0-9]+\.[0-9]+\.[0-9]+$/) { print $i; exit }}')
	DNS=${DNS:-$GW}
	cat <<EOF
$TAP is up for $USR: $ADDR on the LAN ($IF) reaches it.  Now:

    make lan

and on the PDP-11, as root:

    modload /lib/xu.mod && netd && telnetd
    ifconfig eth0 $ADDR netmask $MASK gw $GW dns $DNS

To keep these, put them in /etc/net:

    echo $ADDR > /etc/net; echo $MASK >> /etc/net
    echo $GW >> /etc/net; echo $DNS >> /etc/net

Then from anywhere on the LAN: ping $ADDR, telnet $ADDR.
EOF
	;;
down)
	[ -e $STATE ] && . $STATE
	IF=${IF:-$(ip -4 route show default | awk '{print $5; exit}')}
	if [ "${UFW:-0}" = 1 ] && ufw_active; then
		ufw route delete allow in on $TAP >/dev/null || true
		ufw route delete allow out on $TAP >/dev/null || true
	fi
	ip link del $TAP 2>/dev/null || true	# takes its route with it
	sysctl -qw net.ipv4.ip_forward=${FWD:-0}
	sysctl -qw net.ipv4.conf.$IF.proxy_arp=${PARP:-0}
	rm -f $STATE
	echo "$TAP removed; forwarding and proxy ARP as they were"
	;;
*)
	echo "usage: sudo $0 up [ADDRESS] | down" >&2
	exit 1
	;;
esac
