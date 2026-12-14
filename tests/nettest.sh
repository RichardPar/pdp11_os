#!/bin/sh
# The network tests, one after another, with a summary at the end: the
# DELUA (xu) on the 11/70, raw frames, IP, TCP, and through simh's NAT
# telnet, the web server, the BBS, FTP and sockets; DECnet and NFS when what
# they need is here (else login.py says skip).
#
#	tests/nettest.sh [-q] [-b] [-k] [simh]
#	-q	the DELQA (xq) on the Q-bus 11/73 too
#	-b	then tests/netbench.py: frames and context switches
#	-k	keep going past a failure (the default stops at the first)
#
# Run from the top of the tree after make.  "ping a neighbour" in --ip can
# fail when simh's idling stalls the console (it does on unchanged code);
# a test that fails only there is run once more before it counts.
cd "$(dirname "$0")/.." || exit 1
q= b= k=
while [ $# -gt 0 ]; do
	case $1 in
	-q) q=1 ;;
	-b) b=1 ;;
	-k) k=1 ;;
	-*) echo "usage: tests/nettest.sh [-q] [-b] [-k] [simh]" >&2; exit 2 ;;
	*) break ;;
	esac
	shift
done
simh=${1:-$(make -s -f config.mk -f - <<'EOF' 2>/dev/null
TOP := .
print: ; @echo $(SIMH)
EOF
)}
[ -x "$simh" ] || { echo "nettest: no simh at '$simh'" >&2; exit 2; }

tests="--net
--net --ip
--net --tcp
--net --nat --telnet
--net --nat --web
--net --nat --bbs
--net --nat --ftp
--net --nat --sock
--net --decnet
--net --nat --nfs"
[ -n "$q" ] && tests="$tests
--q22 --net
--q22 --net --ip
--q22 --net --tcp
--q22 --net --nat --telnet
--q22 --net --nat --web
--q22 --net --nat --sock"

logs=$(mktemp -d /tmp/nettest-XXXXXX)
summary=$logs/summary
fails=0
n=0
start=$(date +%s)
echo "$tests" | {
	while read -r t; do
		n=$((n + 1))
		log=$logs/$n.log
		printf '%-28s ' "$t"
		try=1
		while :; do
			python3 tests/login.py "$simh" $t > "$log" 2>&1 </dev/null
			if grep -q 'checks passed' "$log"; then
				r="ok    $(grep -o '[0-9]* checks passed' "$log")"
			elif grep -q '^skip' "$log" && ! grep -q '^FAIL' "$log"; then
				r="skip  $(grep -m1 '^skip' "$log" | cut -c7-)"
			else
				r="FAIL  $(grep -m1 -E '^FAIL|Error' "$log" | sed 's/^FAIL //' | cut -c1-100)"
			fi
			case $r in
			"FAIL  ping a neighbour"*) [ $try = 1 ] && { try=2; continue; } ;;
			esac
			break
		done
		[ $try = 2 ] && r="$r (second try)"
		echo "$r"
		echo "$(printf '%-28s' "$t") $r" >> "$summary"
		case $r in
		FAIL*) fails=$((fails + 1)); echo "      log: $log"; [ -z "$k" ] && break ;;
		esac
	done
	echo
	echo "nettest: $(grep -c '^' "$summary") run, $(grep -c ' ok ' "$summary") passed," \
	     "$(grep -c ' skip ' "$summary") skipped, $fails failed, in $(( $(date +%s) - start ))s"
	if [ -n "$b" ] && [ $fails = 0 ]; then
		echo
		python3 tests/netbench.py "$simh" build/disk.img 2
	fi
	[ $fails = 0 ] && rm -rf "$logs"
	exit $fails
}
