# 2.11BSD's C compiler, passes c0 and c1: see lib/bsdcc/README.
# Not part of "make all" or of any disk image.
BC      := lib/bsdcc
BCO     := $O/bsdcc
BCFLAGS  = $(CPUFLAGS) -Os -mlra -std=gnu89 -fpermissive -fcommon -w -ffreestanding \
           -fno-builtin -fsigned-char -fno-jump-tables -fno-delete-null-pointer-checks \
           -fno-strict-aliasing -fno-tree-loop-distribute-patterns \
           -I$(BC) -Iinclude
BC0     := $(addprefix $(BCO)/,g0.o c00.o c01.o c02.o c03.o c04.o c05.o)
BC1     := $(addprefix $(BCO)/,g1.o c10.o c11.o c12.o c13.o table.o compat.o)

bsdcc: $(BCO)/c0 $(BCO)/c1 $(BCO)/csv.o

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
.PHONY: bsdcc
