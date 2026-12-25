TOP := $(CURDIR)
include config.mk
O := build
# or the goal is whichever rule happens to come first
.DEFAULT_GOAL := all

KSRC_C := $(wildcard sys/kern/*.c sys/dev/*.c)
KOBJ   := $O/sys/machine/low.o $O/lib/libc/mem.o $(KSRC_C:%.c=$O/%.o)	# low.o first
LIBGCC  = $(shell $(CC) $(CPUFLAGS) -print-libgcc-file-name)
LIBOBJ := $(patsubst %,$O/lib/libc/%.o,libc pw sys stubs mem jmp rd stdio scanf malloc exit system stdlib str ctype unix dir cpuname sha256 crc32c time time0 assert socket dnet ndbm ovl cluster rnd cry)
CMDS   := $(basename $(notdir $(wildcard cmd/*.c)))
ETCBIN := init getty
SUID   := passwd su crun cpar
LIBBIN := dnmount nfsmount ftpmount extmount
# pet: set-user-ID to uid 7, which owns /lib/pets (cmd/pet.c)
PLAIN  := $(filter-out $(ETCBIN) $(SUID) $(LIBBIN) pet,$(CMDS))
FSFILES = $(foreach c,$(ETCBIN),/etc/$c:0755=$O/cmd/$c) \
          $(foreach c,$(SUID),/bin/$c:04755=$O/cmd/$c) /bin/pet:04755:7=$O/cmd/pet \
          $(foreach c,$(PLAIN),/bin/$c:0755=$O/cmd/$c) /bin/mv:0755=$O/cmd/cp /bin/tail:0755=$O/cmd/head \
          /bin/gunzip:0755=$O/cmd/gzip /bin/zcat:0755=$O/cmd/gzip /bin/unzip:0755=$O/cmd/zip '/bin/[:0755=$O/cmd/test' \
          /bin/modunload:0755=$O/cmd/modload /bin/lsmod:0755=$O/cmd/modload /bin/loop:0755=$O/cmd/ncp \
          $(foreach c,dndir dntype dndel dnrename,/bin/$c:0755=$O/cmd/dncopy) \
          $(foreach c,$(LIBBIN),/lib/$c:0755=$O/cmd/$c) \
          $(foreach m,$(MODS),/lib/$m.mod:0644=$O/$m.mod) $(BCFILES) $(APPFILES)
# dnmount and fald are dncopy's DAP, with a server round it
$O/cmd/dnmount.o $O/cmd/fald.o: cmd/dncopy.c
MODS   := $(basename $(notdir $(wildcard sys/mod/*.c)))
HDRS   := $(shell find include sys -name '*.h') $(wildcard $(CC))
# lwIP 2.2.1, for netd: see lib/lwip/README
LWIPOBJ := $(patsubst %.c,$O/%.o,$(shell find lib/lwip/src -name '*.c')) $O/lib/lwip/port/chksum.o
LWIPINC := -Ilib/lwip/port -Ilib/lwip/src/include
LWIPHDR := $(shell find lib/lwip -name '*.h')

INI ?= sim/boot.ini

all: $O/disk.img $O/rlroot.img $O/rl01root.img $O/raroot.img

include lib/bsdcc/bsdcc.mk
include lib/bsdmake/bsdmake.mk
include lib/bsdpascal/bsdpascal.mk
include lib/bearssl/bearssl.mk
include apps/apps.mk

$O/cmd/cctest.o: COMMON += -w

$O/%.o: %.s | check-cross
	@mkdir -p $(@D)
	$(AS) -o $@ $<
$O/sys/%.o: sys/%.c $(HDRS) config.mk | check-cross
	@mkdir -p $(@D)
	$(CC) $(KCFLAGS) -c -o $@ $<
$O/lib/lwip/%.o: lib/lwip/%.c $(LWIPHDR) $(HDRS) config.mk | check-cross
	@mkdir -p $(@D)
	$(CC) $(COMMON) $(LWIPINC) -c -o $@ $<
$O/cmd/netd.o: cmd/netd.c $(LWIPHDR) $(HDRS) config.mk | check-cross
	@mkdir -p $(@D)
	$(CC) $(COMMON) $(LWIPINC) -c -o $@ $<
$O/%.o: %.c $(HDRS) config.mk | check-cross
	@mkdir -p $(@D)
	$(CC) $(COMMON) -c -o $@ $<

$O/unix: $(KOBJ)
	$(LD) -z -Ttext 0 -e start -o $@ $(KOBJ) $(LIBGCC)
# A module is linked against the finished kernel.  0xe800: I page 7, after
# the 2 KB of it the kernel's text may use (sys/kern/mod.c).
$O/%.mod: $O/sys/mod/%.o $O/unix tools/mkmod.py
	$(LD) -z -R $O/unix -Ttext 0xe800 -Tdata 0x7400 -e _module -o $O/$*.mod.out $< $(LIBGCC)
	python3 tools/mkmod.py $O/unix $O/$*.mod.out $@
$O/bootblk: $O/boot/rpboot.o
	$(LD) -N -Ttext 0 -e start -o $@ $<
$O/rlbootblk: $O/boot/rlboot.o
	$(LD) -N -Ttext 0 -e start -o $@ $<
$O/rabootblk: $O/boot/raboot.o
	$(LD) -N -Ttext 0 -e start -o $@ $<
# The loader shares I and D space.  0xc000 = 0140000 (ld -Ttext is always hex)
$O/boot/load_c.o: boot/load.c config.mk | check-cross
	@mkdir -p $(@D)
	$(CC) $(filter-out -msplit,$(COMMON)) -m45 -c -o $@ $<
$O/loader: $O/boot/load.o $O/boot/load_c.o
	$(LD) -N -Ttext 0xc000 -e start -o $@ $^ \
	  $(shell $(CC) -m45 -msoft-float -print-libgcc-file-name)

$O/lib/libc/stubs.s: include/sys/syscall.h
	@mkdir -p $(@D)
	awk '/define SYS_/ { n = substr($$2, 5); if (n == "exit") n = "_exit"; \
	  printf "\t.globl _%s\n_%s:\tmov $$%d, r0\n\ttrap 0\n\tbcs 1f\n\trts pc\n1:\tjmp *$$cerror\n", n, n, $$3 }' $< > $@
$O/lib/libc/stubs.o: $O/lib/libc/stubs.s
	$(AS) -o $@ $<
$O/libc.a: $(LIBOBJ)
	rm -f $@
	$(AR) rcs $@ $^
# ld for the build machine: it links overlaid programs (-Z), as on the PDP-11.
$O/ld.host: lib/bsdcc/ld.c
	@mkdir -p $(@D)
	cc -O2 -o $@ $<
# ovtest: more than 64 KB of code, in three overlays (tests/ov)
OVOBJ := $O/tests/ov/main.o $(foreach n,1 2 3,$O/tests/ov/part$n.o)
$O/tests/ov/main.o: tests/ov/ov.h
$O/tests/ov/part%.o: tests/ov/part.c tests/ov/ov.h $(HDRS) config.mk | check-cross
	@mkdir -p $(@D)
	$(CC) $(COMMON) -DN=$* -c -o $@ $<
$O/ovtest: $O/lib/crt/crt0.o $(OVOBJ) $O/libc.a $O/ld.host
	$O/ld.host -o $@ $O/lib/crt/crt0.o $O/tests/ov/main.o $(foreach n,1 2 3,-Z $O/tests/ov/part$n.o) \
	  -Y $O/libc.a $(LIBGCC)
# The old dbm calls, for the native cc's -ldbm (ndbm itself is in libc)
$O/libdbm.a: $O/lib/libdbm/dbm.o
	rm -f $@
	$(AR) rcs $@ $^
$O/liblwip.a: $(LWIPOBJ)
	rm -f $@
	$(AR) rcs $@ $^
$O/cmd/netd: $O/cmd/netd.o $O/lib/crt/crt0.o $O/liblwip.a $O/libc.a
	$(LD) -z -Ttext 0 -e _start -s -o $@ $O/lib/crt/crt0.o $< $O/liblwip.a $O/libc.a $(LIBGCC)
# basic: its arithmetic is libgcc's (tools/libgcc), or an FP11's
BASOBJ := $(patsubst %,$O/lib/basic/%.o,compile run num mat using fp11 decf)
# decf.o: the F half of libgcc's decfp.c; the D half would cost 5 KB of the 64 KB of code
$O/lib/basic/decf.o: tools/libgcc/decfp.c config.mk | check-cross
	@mkdir -p $(@D)
	$(CC) $(COMMON) -DDECFP_F_ONLY -c -o $@ $<
$O/cmd/basic.o $O/lib/basic/compile.o $O/lib/basic/run.o $O/lib/basic/num.o $O/lib/basic/mat.o $O/lib/basic/using.o: lib/basic/basic.h lib/basic/num.h
# compile and run take turns at the same addresses (overlays, ld -Z): never both at once
$O/cmd/basic: $O/cmd/basic.o $(BASOBJ) $O/lib/crt/crt0.o $O/libc.a $O/ld.host
	$O/ld.host -o $@ $O/lib/crt/crt0.o $< $(filter-out %/compile.o %/run.o,$(BASOBJ)) \
	  -Z $O/lib/basic/compile.o -Z $O/lib/basic/run.o -Y $O/libc.a $(LIBGCC)
# X clients, with lib/xlib
XCMDS := xclock xterm xdesk xfilemanager xviewer xedit
XOBJ := $O/lib/xlib/xlib.o $O/lib/xlib/xui.o
# xfract: its FP11 half is the one thing built to use the FPU
FRACTOBJ := $O/lib/fract/fixed.o $O/lib/fract/fpu.o
$O/lib/fract/fpu.o: lib/fract/fpu.c lib/fract/fract.h $(HDRS) config.mk | check-cross
	@mkdir -p $(@D)
	$(CC) $(filter-out -msoft-float,$(COMMON)) -mfpu -c -o $@ $<
$O/lib/fract/fixed.o: lib/fract/fract.h
$O/cmd/xfract.o: lib/fract/fract.h
$O/cmd/xfract: $O/cmd/xfract.o $(FRACTOBJ) $(XOBJ) $O/lib/crt/crt0.o $O/libc.a
	$(LD) -z -Ttext 0 -e _start -s -o $@ $O/lib/crt/crt0.o $< $(FRACTOBJ) $(XOBJ) $O/libc.a $(LIBGCC)
$(XCMDS:%=$O/cmd/%): $O/cmd/%: $O/cmd/%.o $(XOBJ) $O/lib/crt/crt0.o $O/libc.a
	$(LD) -z -Ttext 0 -e _start -s -o $@ $O/lib/crt/crt0.o $< $(XOBJ) $O/libc.a $(LIBGCC)

# the archivers, with what they share
ACMDS := gzip zip lha tar
ARCOBJ := $(patsubst %.c,$O/%.o,$(wildcard lib/arc/*.c))
$(ARCOBJ) $(ACMDS:%=$O/cmd/%.o): lib/arc/arc.h
$O/libarc.a: $(ARCOBJ)
	rm -f $@
	$(AR) rcs $@ $^
# the text-mode windowing toolkit (include/tui.h, docs/tui.md), and its demo
TUIOBJ := $O/lib/tui/tui.o $O/lib/tui/tuiw.o $O/lib/tui/tuiv.o
$(TUIOBJ) $O/cmd/tuidemo.o: include/tui.h
$O/libtui.a: $(TUIOBJ)
	rm -f $@
	$(AR) rcs $@ $^
$O/cmd/tuidemo: $O/cmd/tuidemo.o $O/libtui.a $O/lib/crt/crt0.o $O/libc.a
	$(LD) -z -Ttext 0 -e _start -s -o $@ $O/lib/crt/crt0.o $< $O/libtui.a $O/libc.a $(LIBGCC)

# config: drawn with the tui library
$O/cmd/config: $O/cmd/config.o $O/libtui.a $O/lib/crt/crt0.o $O/libc.a
	$(LD) -z -Ttext 0 -e _start -s -o $@ $O/lib/crt/crt0.o $< $O/libtui.a $O/libc.a $(LIBGCC)
$O/cmd/config.o: include/tui.h

$(ACMDS:%=$O/cmd/%): $O/cmd/%: $O/cmd/%.o $O/libarc.a $O/lib/crt/crt0.o $O/libc.a
	$(LD) -z -Ttext 0 -e _start -s -o $@ $O/lib/crt/crt0.o $< $O/libarc.a $O/libc.a $(LIBGCC)

$O/cmd/%: $O/cmd/%.o $O/lib/crt/crt0.o $O/libc.a
	$(LD) -z -Ttext 0 -e _start -s -o $@ $O/lib/crt/crt0.o $< $O/libc.a $(LIBGCC)

$O/root.fs: $(CMDS:%=$O/cmd/%) $(MODS:%=$O/%.mod) $(BCDEPS) $(APPDEPS) tools/mkfs.py $(wildcard etc/* etc/basic/* etc/pkg/* www/*)
	python3 tools/mkfs.py $@ etc/manifest etc/initial-passwords $(FSFILES)
$O/disk.img: $O/unix $O/bootblk $O/loader $O/root.fs tools/mkdisk.py
	python3 tools/mkdisk.py $O/bootblk $O/loader $O/unix $O/root.fs $@
$O/rlroot.fs: $(CMDS:%=$O/cmd/%) $(MODS:%=$O/%.mod) $(BCDEPS) $(APPDEPS) tools/mkfs.py $(wildcard etc/* etc/basic/* etc/pkg/* www/*)
	python3 tools/mkfs.py --rl02 $@ etc/manifest etc/initial-passwords $(FSFILES)
# The same system on a bootable RL02 pack
$O/rlroot.img: $O/unix $O/rlbootblk $O/loader $O/rlroot.fs tools/mkdisk.py
	python3 tools/mkdisk.py --rl02 $O/rlbootblk $O/loader $O/unix $O/rlroot.fs $@
# And on an RL01, half the size
$O/rl01root.fs: $(CMDS:%=$O/cmd/%) $(MODS:%=$O/%.mod) $(BCDEPS) $(APPDEPS) tools/mkfs.py $(wildcard etc/* etc/basic/* etc/pkg/* www/*)
	python3 tools/mkfs.py --rl01 $@ etc/manifest etc/initial-passwords $(FSFILES)
$O/rl01root.img: $O/unix $O/rlbootblk $O/loader $O/rl01root.fs tools/mkdisk.py
	python3 tools/mkdisk.py --rl01 $O/rlbootblk $O/loader $O/unix $O/rl01root.fs $@
# And on an MSCP disk the size of an RA81, behind a UDA50 or the like
$O/raroot.fs: $(CMDS:%=$O/cmd/%) $(MODS:%=$O/%.mod) $(BCDEPS) $(APPDEPS) tools/mkfs.py $(wildcard etc/* etc/basic/* etc/pkg/* www/*)
	python3 tools/mkfs.py --ra81 $@ etc/manifest etc/initial-passwords $(FSFILES)
$O/raroot.img: $O/unix $O/rabootblk $O/loader $O/raroot.fs tools/mkdisk.py
	python3 tools/mkdisk.py --ra81 $O/rabootblk $O/loader $O/unix $O/raroot.fs $@
# The same system with an oversized kernel, to test the loader.
$O/unix.big: $(KOBJ) $O/tests/pad.o
	$(LD) -z -Ttext 0 -e start -o $@ $(firstword $(KOBJ)) $O/tests/pad.o \
	  $(wordlist 2,99,$(KOBJ)) $(LIBGCC)
$O/big.img: $O/unix.big $O/bootblk $O/loader $O/root.fs tools/mkdisk.py
	python3 tools/mkdisk.py $O/bootblk $O/loader $O/unix.big $O/root.fs $@

check-cross:
	@command -v $(CC) >/dev/null || { \
	 echo "no cross compiler at $(CC): run tools/build-toolchain.sh or set CROSS" >&2; exit 1; }

# The running system lives on run/disk.img so that a rebuild never destroys
# users' files.  `make fresh` replaces it with the newly built image.
run/disk.img:
	@$(MAKE) --no-print-directory fresh
fresh: all
	@mkdir -p run
	cp --sparse=always $O/disk.img run/disk.img
# Install the new kernel and programs, keeping accounts and files.
upgrade: all
	@[ -f run/disk.img ] || { echo "no run/disk.img yet: use 'make run'" >&2; exit 1; }
	python3 tools/upgrade.py $(FORCE) run/disk.img $O/disk.img
run: run/disk.img
	@[ ! $O/disk.img -nt run/disk.img ] || echo "note: build is newer than run/disk.img; 'make upgrade' installs it"
	$(SIMH) $(INI)

# Boot with RL02 packs in drives 0 and 1, creating blank ones if needed.
rl02: run/disk.img
	@for i in 0 1; do [ -f run/rl$$i.img ] || truncate -s 10485760 run/rl$$i.img; done
	$(SIMH) sim/rl02.ini

# With the DELUA on simh's NAT network: telnet localhost 2323 logs in.
net: run/disk.img
	$(SIMH) sim/net.ini

# Every device: a second RP06, two RL02s and two RK05s (blank packs made here
# the first time), the DZ11 and the DELUA.
full: run/disk.img
	@[ -f run/rp1.img ] || truncate -s 174423040 run/rp1.img
	@for i in 0 1; do [ -f run/rl$$i.img ] || truncate -s 10485760 run/rl$$i.img; done
	@for i in 0 1; do [ -f run/rk$$i.img ] || truncate -s 2494464 run/rk$$i.img; done
	$(SIMH) sim/full.ini

# As full, with the DELUA on tap0: the PDP-11 on this machine's LAN.  Needs
# `sudo tools/lan-tap.sh up` first.
lan: run/disk.img
	@ip link show tap0 >/dev/null 2>&1 || { echo "no tap0: run 'sudo tools/lan-tap.sh up' first" >&2; exit 1; }
	@[ -f run/rp1.img ] || truncate -s 174423040 run/rp1.img
	@for i in 0 1; do [ -f run/rl$$i.img ] || truncate -s 10485760 run/rl$$i.img; done
	@for i in 0 1; do [ -f run/rk$$i.img ] || truncate -s 2494464 run/rk$$i.img; done
	$(SIMH) sim/lan.ini

# As full, with the DELUA on tap2 in a bridge with a wired port: the PDP-11
# on the LAN with its own MAC address.  Set up tap2 first (sim/tap2.netdev).
bridge: run/disk.img
	@ip link show tap2 >/dev/null 2>&1 || { echo "no tap2: see sim/tap2.netdev" >&2; exit 1; }
	@[ -f run/rp1.img ] || truncate -s 174423040 run/rp1.img
	@for i in 0 1; do [ -f run/rl$$i.img ] || truncate -s 10485760 run/rl$$i.img; done
	@for i in 0 1; do [ -f run/rk$$i.img ] || truncate -s 2494464 run/rk$$i.img; done
	$(SIMH) sim/bridge.ini

# Divide run/disk.img: partition 1, MB megabytes (10 if not given), for the
# system; the rest for an ext filesystem (EXTFS: ext2, ext3 or ext4), made
# from directory EXT if given (mke2fs -d), mounted on the PDP-11 with
# mount /dev/rootp2 /mnt.  The system's filesystem must already fit in
# partition 1; nothing is changed if not.
MB ?= 10
EXTFS ?= ext3
part: run/disk.img
	python3 tools/part.py run/disk.img $(MB) $(if $(EXT),--$(EXTFS) $(EXT))

# The system on an RL02 pack, run/rlroot.img: as run, fresh and upgrade.
run/rlroot.img:
	@$(MAKE) --no-print-directory fresh-rl
fresh-rl: all
	@mkdir -p run
	cp --sparse=always $O/rlroot.img run/rlroot.img
upgrade-rl: all
	@[ -f run/rlroot.img ] || { echo "no run/rlroot.img yet: use 'make run-rl'" >&2; exit 1; }
	python3 tools/upgrade.py $(FORCE) run/rlroot.img $O/rlroot.img
run-rl: run/rlroot.img
	$(SIMH) sim/rlboot.ini

# The system on an MSCP disk, run/raroot.img.
run/raroot.img:
	@$(MAKE) --no-print-directory fresh-ra
fresh-ra: all
	@mkdir -p run
	cp --sparse=always $O/raroot.img run/raroot.img
upgrade-ra: all
	@[ -f run/raroot.img ] || { echo "no run/raroot.img yet: use 'make run-ra'" >&2; exit 1; }
	python3 tools/upgrade.py $(FORCE) run/raroot.img $O/raroot.img
run-ra: run/raroot.img
	$(SIMH) sim/raboot.ini

# And on an RL01, run/rl01root.img.
run/rl01root.img:
	@$(MAKE) --no-print-directory fresh-rl01
fresh-rl01: all
	@mkdir -p run
	cp --sparse=always $O/rl01root.img run/rl01root.img
upgrade-rl01: all
	@[ -f run/rl01root.img ] || { echo "no run/rl01root.img yet: use 'make run-rl01'" >&2; exit 1; }
	python3 tools/upgrade.py $(FORCE) run/rl01root.img $O/rl01root.img
run-rl01: run/rl01root.img
	$(SIMH) sim/rl01boot.ini

check-host:
	python3 tests/test_mkdisk.py
	@mkdir -p $O
	cc -O2 -DDECFP_HOST -o $O/decfp.host tools/libgcc/test.c tools/libgcc/decfp.c -lquadmath -lm
	$O/decfp.host
$O/cctest.host: cmd/cctest.c
	@mkdir -p $(@D)
	cc -DHOST -fwrapv -O1 -w -o $@ $<
check: check-host all $O/cctest.host $O/big.img $(BSLPKG)
	python3 tests/login.py $(SIMH)
	python3 tests/models.py $(SIMH)
	python3 tests/login.py $(SIMH) --q22
	python3 tests/login.py $(SIMH) --rh11
	python3 tests/login.py $(SIMH) --rh11 --rp
	python3 tests/login.py $(SIMH) --kl
	python3 tests/login.py $(SIMH) --both
	python3 tests/login.py $(SIMH) --upgrade
	python3 tests/login.py $(SIMH) --rl
	python3 tests/login.py $(SIMH) --big
	python3 tests/login.py $(SIMH) --badboot
	python3 tests/tu58.py $(SIMH)
	python3 tests/sched.py $(SIMH)
	python3 tests/login.py $(SIMH) --nofpu
	python3 tests/login.py $(SIMH) --rlroot
	python3 tests/login.py $(SIMH) --rlroot --upgrade
	python3 tests/login.py $(SIMH) --rlboot3
	python3 tests/login.py $(SIMH) --rl01root
	python3 tests/login.py $(SIMH) --rl01root --upgrade
	python3 tests/login.py $(SIMH) --raroot
	python3 tests/login.py $(SIMH) --raroot --upgrade
	python3 tests/login.py $(SIMH) --raroot --grow
	python3 tests/login.py $(SIMH) --raroot --q22
	python3 tests/login.py $(SIMH) --ra
	python3 tests/login.py $(SIMH) --ra --q22
	python3 tests/login.py $(SIMH) --rl --tools
	python3 tests/login.py $(SIMH) --rl --arc
	python3 tests/login.py $(SIMH) --script
	python3 tests/login.py $(SIMH) --text
	python3 tests/login.py $(SIMH) --rl --fsck
	python3 tests/login.py $(SIMH) --rp
	python3 tests/login.py $(SIMH) --part
	python3 tests/login.py $(SIMH) --net
	python3 tests/login.py $(SIMH) --net --big
	python3 tests/login.py $(SIMH) --net --ip
	python3 tests/login.py $(SIMH) --net --tcp
	python3 tests/login.py $(SIMH) --net --nat --telnet
	python3 tests/login.py $(SIMH) --net --nat --web
	python3 tests/login.py $(SIMH) --net --nat --bbs
	python3 tests/login.py $(SIMH) --net --nat --ftp
	python3 tests/login.py $(SIMH) --net --nat --tls
	python3 tests/login.py $(SIMH) --net --nat --sock
	python3 tests/login.py $(SIMH) --q22 --net
	python3 tests/login.py $(SIMH) --q22 --net --ip
	python3 tests/login.py $(SIMH) --q22 --net --tcp
	python3 tests/login.py $(SIMH) --q22 --net --nat --telnet
	python3 tests/login.py $(SIMH) --q22 --net --nat --web
	python3 tests/login.py $(SIMH) --q22 --net --nat --sock
# The Programmer's Manual: needs groff, ghostscript (ps2pdf), python3.
MANDATE ?= $(shell date '+%B %Y')
manual: tools/mkman.py docs/commands.md $(wildcard doc/man/*)
	@mkdir -p $O/manual
	python3 tools/mkman.py $O/manual/manual.tr "$(MANDATE)"
	preconv $O/manual/manual.tr | tbl | troff -man -b -Tps | grops > $O/manual/manual.ps
	ps2pdf $O/manual/manual.ps docs/manual.pdf
	groff -man -t -Tutf8 -k -P-cbou $O/manual/manual.tr > docs/manual.txt

clean:
	rm -rf $O

.SECONDARY:
.PHONY: part all run-ra fresh-ra upgrade-ra run-rl fresh-rl upgrade-rl run-rl01 fresh-rl01 upgrade-rl01 rl02 net full lan bridge run fresh upgrade check check-host check-cross clean manual
