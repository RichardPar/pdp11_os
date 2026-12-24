# make: 2.11BSD's, see lib/bsdmake/README.  On every disk image as /bin/make.
BM      := lib/bsdmake
BMO     := $O/bsdmake
BMFLAGS  = $(filter-out -I$(BC),$(BCFLAGS)) -I$(BM) -Dunix=1
BMOBJ   := $(addprefix $(BMO)/,ident.o main.o doname.o misc.o files.o dosys.o gram.o)
BMDEPS  := $(BM)/defs $(BM)/bsdmake.mk $(wildcard config.mk)

# gram.y is turned into C by the yacc built for the build machine (bsdcc.mk)
$(BMO)/gram.c: $(BM)/gram.y $(BCO)/host/yacc
	@mkdir -p $(@D)
	cd $(BMO) && $(TOP)/$(BCO)/host/yacc $(TOP)/$(BM)/gram.y && mv y.tab.c gram.c
$(BMO)/gram.o: $(BMO)/gram.c $(BMDEPS) | check-cross
	$(CC) $(BMFLAGS) -c -o $@ $<
$(BMO)/%.o: $(BM)/%.c $(BMDEPS) | check-cross
	@mkdir -p $(@D)
	$(CC) $(BMFLAGS) -c -o $@ $<
$(BMO)/make: $(BMOBJ) $O/lib/crt/crt0.o $O/libc.a
	$(BCLINK)

make-cmd: $(BMO)/make
BCFILES += /bin/make:0755=$(BMO)/make /usr/examples/make:0755= \
           $(foreach f,Makefile main.c twice.c msg.h,/usr/examples/make/$f:0644=$(BM)/examples/$f)
BCDEPS  += $(BMO)/make $(wildcard $(BM)/examples/*)
.PHONY: make-cmd
