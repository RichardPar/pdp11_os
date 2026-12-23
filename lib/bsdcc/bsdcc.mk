# 2.11BSD's C compiler (c0, c1) with our as and ld: see lib/bsdcc/README.
# On every disk image: BCFILES is part of FSFILES in the Makefile.
BC      := lib/bsdcc
BCO     := $O/bsdcc
BCFLAGS  = $(CPUFLAGS) -Os -mlra -std=gnu89 -fpermissive -fcommon -w -ffreestanding \
           -fno-builtin -fsigned-char -fno-jump-tables -fno-delete-null-pointer-checks \
           -fno-strict-aliasing -fno-tree-loop-distribute-patterns \
           -I$(BC) -Iinclude
BC0     := $(addprefix $(BCO)/,g0.o c00.o c01.o c02.o c03.o c04.o c05.o)
BC1     := $(addprefix $(BCO)/,g1.o c10.o c11.o c12.o c13.o table.o compat.o)

BCBIN   := c0 c1 c2 cpp as ld cc yacc.bin
# what the images depend on
BCDEPS   = $(addprefix $(BCO)/,$(BCBIN) libcc.a) $O/libc.a $O/libdbm.a $O/lib/crt/crt0.o $O/ovtest \
           $(BC)/yacc/yaccpar $(wildcard $(BC)/include/*.h $(BC)/include/*/*.h $(BC)/examples/*.c) \
           Makefile $(BC)/bsdcc.mk
bsdcc: $(addprefix $(BCO)/,$(BCBIN) libcc.a)

# link a program for the PDP-11 from its objects
BCLINK   = $(LD) -z -Ttext 0 -e _start -o $@ $O/lib/crt/crt0.o $(filter %.o,$(filter-out %/crt0.o,$^)) $O/libc.a $(LIBGCC)

# yacc: 2.11BSD's, built twice.  (Its "start" is also crt0's _start.)  The one for the build machine makes cpp's
# parser, so the build needs no yacc of its own.
YSRC    := $(addprefix $(BC)/yacc/,y1.c y2.c y3.c y4.c)
$(BCO)/host/yacc: $(YSRC) $(BC)/yacc/dextern $(BC)/yacc/files
	@mkdir -p $(@D)
	cc -std=gnu89 -w -DPARSER='"$(TOP)/$(BC)/yacc/yaccpar"' -o $@ $(YSRC)
$(BCO)/yacc/%.o: $(BC)/yacc/%.c $(BC)/yacc/dextern $(BC)/yacc/files | check-cross
	@mkdir -p $(@D)
	$(CC) $(BCFLAGS) -DPARSER='"/lib/yaccpar"' -Dstart=ystart -DPDP11_OS -c -o $@ $<
$(BCO)/yacc.bin: $(addprefix $(BCO)/yacc/,y1.o y2.o y3.o y4.o) $O/lib/crt/crt0.o $O/libc.a
	$(BCLINK)

# cpp
CPPFL    = $(BCFLAGS) -Dpdp11=1 -Dunix=1 -DFLEXNAMES -DBSD2_11 -Drindex=strrchr -Dindex=strchr
$(BCO)/cpy.c: $(BC)/cpy.y $(BCO)/host/yacc
	cd $(BCO)/host && ./yacc $(TOP)/$(BC)/cpy.y && mv y.tab.c ../cpy.c
$(BCO)/cpp.o: $(BC)/cpp.c | check-cross
	@mkdir -p $(@D)
	$(CC) $(CPPFL) -c -o $@ $<
$(BCO)/cpy.o: $(BCO)/cpy.c $(BC)/yylex.c | check-cross
	$(CC) $(CPPFL) -c -o $@ $<
$(BCO)/cpp: $(BCO)/cpp.o $(BCO)/cpy.o $O/lib/crt/crt0.o $O/libc.a
	$(BCLINK)

# c2, the optimiser (cc -O)
$(BCO)/g2.o $(BCO)/c20.o $(BCO)/c21.o: $(BC)/c2.h
$(BCO)/c2: $(addprefix $(BCO)/,g2.o c20.o c21.o) $O/lib/crt/crt0.o $O/libc.a
	$(BCLINK)

# what compiled programs need besides libc: function entry and long arithmetic
$(BCO)/lrt.o: $(BC)/lrt.c | check-cross
	@mkdir -p $(@D)
	$(CC) $(BCFLAGS) -c -o $@ $<
$(BCO)/libcc.a: $(BCO)/csv.o $(BCO)/lrt.o
	rm -f $@
	$(AR) rcs $@ $^

# the assembler, linker and driver are ordinary programs of our own
$(BCO)/cc: $O/$(BC)/cc.o $O/lib/crt/crt0.o $O/libc.a
	$(BCLINK)
$(BCO)/as: $O/$(BC)/as.o $O/lib/crt/crt0.o $O/libc.a
	$(LD) -z -Ttext 0 -e _start -o $@ $O/lib/crt/crt0.o $O/$(BC)/as.o $O/libc.a $(LIBGCC)
$(BCO)/ld: $O/$(BC)/ld.o $O/lib/crt/crt0.o $O/libc.a
	$(LD) -z -Ttext 0 -e _start -o $@ $O/lib/crt/crt0.o $O/$(BC)/ld.o $O/libc.a $(LIBGCC)

$(BCO)/%.o: $(BC)/%.c $(BC)/c0.h $(BC)/c1.h | check-cross
	@mkdir -p $(@D)
	$(CC) $(BCFLAGS) -c -o $@ $<
# the instruction table: cvopt runs on the build machine and writes C
$(BCO)/cvopt: $(BC)/cvopt.c
	@mkdir -p $(@D)
	cc -std=gnu89 -w -o $@ $<
$(BCO)/table.c: $(BC)/optable $(BCO)/cvopt
	$(BCO)/cvopt < $< > $@
$(BCO)/table.o: $(BCO)/table.c $(BC)/c1.h | check-cross
	$(CC) $(BCFLAGS) -c -o $@ $<
$(BCO)/csv.o: $(BC)/csv.s | check-cross
	@mkdir -p $(@D)
	$(AS) -o $@ $<

$(BCO)/c0: $(BC0) $O/lib/crt/crt0.o $O/libc.a
	$(LD) -z -Ttext 0 -e _start -o $@ $O/lib/crt/crt0.o $(BC0) $O/libc.a $(LIBGCC)
$(BCO)/c1: $(BC1) $O/lib/crt/crt0.o $O/libc.a
	$(LD) -z -Ttext 0 -e _start -o $@ $O/lib/crt/crt0.o $(BC1) $O/libc.a $(LIBGCC)
BCFILES = /usr:0755= /usr/include:0755= $(foreach d,sys netinet arpa,/usr/include/$d:0755=) /usr/examples:0755= \
          $(foreach f,hello.c check.c sock.c dbm.c ovmain.c ova.c ovb.c,/usr/examples/$f:0644=$(BC)/examples/$f) \
          $(foreach f,c0 c1 c2 cpp,/lib/$f:0755=$(BCO)/$f) \
          $(foreach f,cc as ld,/bin/$f:0755=$(BCO)/$f) \
          /bin/yacc:0755=$(BCO)/yacc.bin /lib/yaccpar:0644=$(BC)/yacc/yaccpar \
          /lib/crt0.o:0644=$O/lib/crt/crt0.o /lib/libc.a:0644=$O/libc.a \
          /lib/libcc.a:0644=$(BCO)/libcc.a /lib/libdbm.a:0644=$O/libdbm.a /bin/ovtest:0755=$O/ovtest /lib/libgcc.a:0644=$(LIBGCC) \
          $(foreach f,$(patsubst $(BC)/include/%,%,$(wildcard $(BC)/include/*.h $(BC)/include/*/*.h)),/usr/include/$f:0644=$(BC)/include/$f)
bsdcc-files:
	@echo $(BCFILES)
.PHONY: bsdcc bsdcc-files
