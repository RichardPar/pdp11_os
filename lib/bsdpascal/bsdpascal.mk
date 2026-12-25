# Berkeley Pascal from 2.11BSD (pi, px, pix), see lib/bsdpascal/README.  Not on the disk images:
# "make pascal-pkg" makes build/pkg/pascal-VERSION.pkg for "pkg install pascal".
BP      := lib/bsdpascal
BPO     := $O/bsdpascal
BPFLAGS  = $(filter-out -I$(BC),$(BCFLAGS)) -Dunix=1
BPDEPS  := $(BP)/bsdpascal.mk $(wildcard config.mk)

# pi: its sources, in the order mkstr takes their strings (pi1.2strings), and its overlays
PISRC   := ato call case clas const conv cset error fdec func gen hash lab lookup lval main nl proc put \
           rec rval stat string subr tree type var TRdata treen putn yycopy yycosts yyerror yyget yyid \
           yylex yymain yyoptions yypanic yyparse yyprint yyput yyrecover yyseman yytree
PIHDR   := $(wildcard $(BP)/pi/*.h) $(BPO)/pi/y.tab.h
PIOV1   := TRdata ato call case clas const conv cset stat
PIOV2   := gen hash lab lookup string subr tree treen var nl put
PIOV3   := yycopy yycosts yyerror yyget yyid yylex yymain yyoptions yypanic yyparse yyprint yyput yyseman yytree error
PIOV4   := rval proc
PIOV5   := fdec func lval type
PIOV6   := y.tab yyrecover
PIBASE  := main Version putn rec

# The compiler puts a global with no initialiser in .data, not in a common: with old C's headers that
# define their variables in every file that would define them twice.  commons.awk makes them commons.
BPCC     = $(CC) $(BPFLAGS) $(1) -S -o $(2:.o=.s) $(3) && awk -f $(BP)/commons.awk $(2:.o=.s) > $(2:.o=.s2) && $(AS) -o $(2) $(2:.o=.s2)

# The grammar: eyacc's output for pas.y is kept as pi/pas.eyacc.c, and gram.py (2.11BSD did that with an ex
# script) makes y.tab.c and y.tab.h of it.  eyacc keeps pointers in ints, so it cannot be run on the
# build machine; "make pascal-eyacc" builds it for the PDP-11, to make pas.eyacc.c again: run  eyacc pas.y
# there, and copy y.tab.c to lib/bsdpascal/pi/pas.eyacc.c.  mkstr (pi's error strings go to a file) is a
# plain program, run on the build machine.
$(BPO)/host/mkstr: $(BP)/mkstr.c
	@mkdir -p $(@D)
	cc -std=gnu89 -w -o $@ $<
$(BPO)/eyacc/%.o: $(BP)/eyacc/%.c $(BP)/eyacc/ey.h $(BP)/commons.awk | check-cross
	@mkdir -p $(@D)
	$(call BPCC,,$@,$<)
$(BPO)/eyacc/eyacc: $(addprefix $(BPO)/eyacc/,ey0.o ey1.o ey2.o ey3.o ey4.o ey5.o) $O/lib/crt/crt0.o $O/libc.a
	$(BCLINK)
pascal-eyacc: $(BPO)/eyacc/eyacc
.PHONY: pascal-eyacc
$(BPO)/pi/y.tab.c $(BPO)/pi/y.tab.h: $(BP)/pi/pas.eyacc.c $(BP)/gram.py
	@mkdir -p $(BPO)/pi
	cp $< $(BPO)/pi/y.tab.c
	cd $(BPO)/pi && python3 $(TOP)/$(BP)/gram.py y.tab.c y.tab.h
$(BPO)/pi/Version.c: $(BPDEPS)
	@mkdir -p $(@D)
	echo 'char version[] = "pi 1.2 for pdp11_os";' > $@

# each source goes through mkstr (its error strings go to pi1.2strings, in this order) then the compiler
$(BPO)/pi/pi1.2strings: $(PISRC:%=$(BP)/pi/%.c) $(BPO)/pi/y.tab.c $(BPO)/pi/Version.c $(BPO)/host/mkstr $(PIHDR)
	@mkdir -p $(BPO)/pi/tmp
	rm -f $@ $(BPO)/pi/tmp/*.c
	for f in $(PISRC); do (cd $(BP)/pi && $(TOP)/$(BPO)/host/mkstr - $(TOP)/$@ $(TOP)/$(BPO)/pi/tmp/ $$f.c) || exit 1; done
	for f in y.tab Version; do (cd $(BPO)/pi && $(TOP)/$(BPO)/host/mkstr - $(TOP)/$@ $(TOP)/$(BPO)/pi/tmp/ $$f.c) || exit 1; done
$(BPO)/pi/tmp/%.c: $(BPO)/pi/pi1.2strings ;
$(BPO)/pi/%.o: $(BPO)/pi/tmp/%.c $(PIHDR) $(BPDEPS) $(BP)/commons.awk | check-cross
	$(call BPCC,-I$(BP)/pi -I$(BPO)/pi,$@,$<)
PIOBJS  := $(addprefix $(BPO)/pi/,$(addsuffix .o,$(PISRC) y.tab Version))
pascal-objs: $(PIOBJS)
.PHONY: pascal-objs

# pi links with overlays (ld -Z), as 2.11BSD did: its code is over 64 KB
$(BPO)/compat.o: $(BC)/compat.c | check-cross
	@mkdir -p $(@D)
	$(CC) $(BPFLAGS) -c -o $@ $<
$(BPO)/pi/pi: $(PIOBJS) $(BPO)/compat.o $O/lib/crt/crt0.o $O/libc.a $O/ld.host
	$O/ld.host -o $@ $O/lib/crt/crt0.o $(PIBASE:%=$(BPO)/pi/%.o) $(BPO)/compat.o \
	  $(foreach n,1 2 3 4 5 6,-Z $(PIOV$n:%=$(BPO)/pi/%.o)) -Y $O/libc.a $(LIBGCC)

# px: the p-code interpreter, mostly PDP-11 assembler.  The sources are joined, as 2.11BSD's Makefile did
PX      := $(BP)/px
PXASM   := 00int 02rel 02relset 03bool 04as 05lv 06add 07sub 10mul 12div 13mod 14neg 16dvd 17ind 17rv \
           20con 21rang 24case 24pxp 25set 26for 27conv 30atof 30getname 30io 30iosubs 30read 30write 34fun opcode
PXC     := int exit palloc pcttot pdattim perror pwrite pxcompat pfmt pmath
# px has its own stdio-like routines and malloc: they get other names, or they would be libc's
PXREN   := fflush putc getc getw fopen puts ferror free
PXDEF   := $(foreach n,$(PXREN),-D$n=px$n)
PXSED   := $(foreach n,$(PXREN),-e 's/\b_$n\b/_px$n/g')
$(BPO)/host/as: $(BC)/as.c
	@mkdir -p $(@D)
	cc -std=gnu89 -w -O2 -o $@ $<
# E.h and E.s: the run-time error numbers, for C and for the assembler
$(BPO)/px/E.h: $(PX)/Edata
	@mkdir -p $(@D)
	sed -e 's/^/#define /' $< > $@
$(BPO)/px/E.s: $(PX)/Edata
	@mkdir -p $(@D)
	sed -e 's/ / = /' -e 's/$$/./' $< > $@
$(BPO)/px/as.s: $(BPO)/px/E.s $(PXASM:%=$(PX)/%.s) $(PX)/px.sed $(BPDEPS)
	cat $(BPO)/px/E.s $(PXASM:%=$(PX)/%.s) | sed -f $(PX)/px.sed $(PXSED) > $@
$(BPO)/px/as.o: $(BPO)/px/as.s $(BPO)/host/as
	$(BPO)/host/as -o $@ $<
$(BPO)/px/%.o: $(PX)/%.s $(BPO)/host/as $(BPDEPS)
	@mkdir -p $(@D)
	sed $(PXSED) $< > $(@:.o=.s)
	$(BPO)/host/as -o $@ $(@:.o=.s)
$(BPO)/px/%.o: $(PX)/%.c $(BPO)/px/E.h $(PX)/0x.h $(BP)/commons.awk $(BPDEPS) | check-cross
	$(call BPCC,-I$(PX) -I$(BPO)/px -DHZ=60.0 $(PXDEF),$@,$<)
PXOBJS  := $(addprefix $(BPO)/px/,as.o getc.o putc.o math.o $(PXC:%=%.o))
$(BPO)/px/px: $(PXOBJS) $(BCO)/csv.o $O/lib/crt/crt0.o $O/libc.a
	$(BCLINK)

# obj's first 1024 bytes: a program that runs px on the file (stub.s)
$(BPO)/px/stub.o: $(PX)/stub.s $(BPO)/host/as
	$(BPO)/host/as -o $@ $<
$(BPO)/px/npx_header: $(BPO)/px/stub.o
	$(LD) -z -Ttext 0 -e _start -o $@.out $<
	python3 -c "import sys; d = open(sys.argv[1], 'rb').read(); assert len(d) <= 1024, len(d); open(sys.argv[2], 'wb').write(d.ljust(1024, bytes(1)))" $@.out $@

# pix: pi, then px
$(BPO)/pi/pix.o: $(BP)/pi/pix.c $(BPDEPS) $(BP)/commons.awk | check-cross
	$(call BPCC,,$@,$<)
$(BPO)/pi/pix: $(BPO)/pi/pix.o $O/lib/crt/crt0.o $O/libc.a
	$(BCLINK)

pascal-bins: $(BPO)/pi/pi $(BPO)/pi/pix $(BPO)/px/px $(BPO)/px/npx_header $(BPO)/pi/pi1.2strings
.PHONY: pascal-bins

# the package: pkg install pascal.  Not on the disk images.
PASVER  := 1.0
PASROOT := $(BPO)/pkgroot
PASPKG  := $O/pkg/pascal-$(PASVER).pkg
$(PASPKG): pascal-bins $(wildcard $(BP)/examples/*.p) $(BP)/pi/how_pi $(BP)/pi/how_pix tools/mkpkg.py
	rm -rf $(PASROOT)
	mkdir -p $(PASROOT)/bin $(PASROOT)/lib/pascal $(PASROOT)/usr/examples/pascal
	install -m 0755 $(BPO)/pi/pi $(BPO)/pi/pix $(BPO)/px/px $(PASROOT)/bin
	install -m 0644 $(BPO)/pi/pi1.2strings $(BPO)/px/npx_header $(BP)/pi/how_pi $(BP)/pi/how_pix $(PASROOT)/lib/pascal
	install -m 0644 $(BP)/examples/*.p $(PASROOT)/usr/examples/pascal
	python3 tools/mkpkg.py pkg pascal $(PASVER) $(PASROOT) $O/pkg -m "Berkeley Pascal: pi, px and pix"
	python3 tools/mkpkg.py index $O/pkg
pascal-pkg: $(PASPKG)
.PHONY: pascal-pkg
