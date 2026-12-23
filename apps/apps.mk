# Applications: bigger than a command, each in a directory of its own.
# APPFILES is part of FSFILES in the Makefile, so they are on every disk image.

# bbs: see apps/bbs/README.md
BBSLIB  := $O/apps/bbs/store.o $O/apps/bbs/term.o
BBSTEXT := $(wildcard apps/bbs/data/*)
BBSBIN  := $O/apps/bbs/bbs $O/apps/bbs/bbsadm $O/apps/bbs/bbsxfer
$O/apps/bbs/bbs: $(patsubst %,$O/apps/bbs/%.o,bbs msg chat files) $(BBSLIB)
# bbsadm has overlays: what it does for the sysop's pages, the files and the setting up
ADMBASE := $(patsubst %,$O/apps/bbs/%.o,bbsadm chat) $(BBSLIB)
ADMOVL  := $(patsubst %,$O/apps/bbs/%.o,adpages adfiles adsetup)
$O/apps/bbs/bbsadm: $O/lib/crt/crt0.o $(ADMBASE) $(ADMOVL) $O/libtui.a $O/libc.a $O/ld.host
	$O/ld.host -o $@ $O/lib/crt/crt0.o $(ADMBASE) $(foreach o,$(ADMOVL),-Z $o) -Y $O/libtui.a $O/libc.a $(LIBGCC)
$O/apps/bbs/bbsxfer: $O/apps/bbs/bbsxfer.o
$(filter-out %/bbsadm,$(BBSBIN)): $O/lib/crt/crt0.o $O/libc.a
	$(LD) -z -Ttext 0 -e _start -s -o $@ $O/lib/crt/crt0.o $(filter-out %/crt0.o,$(filter %.o,$^)) $(filter %/libtui.a,$^) $O/libc.a $(LIBGCC)
$(patsubst apps/bbs/%.c,$O/apps/bbs/%.o,$(wildcard apps/bbs/*.c)): apps/bbs/bbs.h apps/bbs/call.h apps/bbs/bbsadm.h

APPFILES := $(foreach b,$(BBSBIN),/bin/$(notdir $b):0755=$b) /lib/bbs:0755= \
	$(foreach t,$(BBSTEXT),/lib/bbs/$(notdir $t):0644=$t)
APPDEPS := $(BBSBIN) $(BBSTEXT)
