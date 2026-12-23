# Applications: bigger than a command, each in a directory of its own.
# APPFILES is part of FSFILES in the Makefile, so they are on every disk image.

# bbs: see apps/bbs/README.md
BBSLIB  := $O/apps/bbs/store.o $O/apps/bbs/term.o
BBSTEXT := $(wildcard apps/bbs/data/*)
BBSBIN  := $O/apps/bbs/bbs $O/apps/bbs/bbsadm $O/apps/bbs/bbsxfer
$O/apps/bbs/bbs: $(patsubst %,$O/apps/bbs/%.o,bbs msg chat files) $(BBSLIB)
$O/apps/bbs/bbsadm: $(patsubst %,$O/apps/bbs/%.o,bbsadm chat) $(BBSLIB) $O/libtui.a
$O/apps/bbs/bbsxfer: $O/apps/bbs/bbsxfer.o
$(BBSBIN): $O/lib/crt/crt0.o $O/libc.a
	$(LD) -z -Ttext 0 -e _start -s -o $@ $O/lib/crt/crt0.o $(filter-out %/crt0.o,$(filter %.o,$^)) $(filter %/libtui.a,$^) $O/libc.a $(LIBGCC)
$(patsubst apps/bbs/%.c,$O/apps/bbs/%.o,$(wildcard apps/bbs/*.c)): apps/bbs/bbs.h apps/bbs/call.h

APPFILES := $(foreach b,$(BBSBIN),/bin/$(notdir $b):0755=$b) /lib/bbs:0755= \
	$(foreach t,$(BBSTEXT),/lib/bbs/$(notdir $t):0644=$t)
APPDEPS := $(BBSBIN) $(BBSTEXT)
