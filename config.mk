# Build configuration.  Override on the command line or in config.local.mk.
CROSS ?= $(TOP)/toolchain/bin/pdp11-aout-
SIMH  ?= $(TOP)/../open-simh-simh-87eb7d5/BIN/pdp11
-include $(TOP)/config.local.mk

CC := $(CROSS)gcc
AS := $(CROSS)as
LD := $(CROSS)ld

AR := $(CROSS)ar

CPUFLAGS := -msplit -msoft-float
# -mlra: gcc 14's older register allocator, its default for the PDP-11, can
# lose count of the arguments pushed for a call and then address the caller's
# arguments at the wrong stack offset (seen in sys/kern/sock.c, where it wrote
# a socket's data over the kernel), and crashes compiling sscanf.  LRA does
# neither.
COMMON   := $(CPUFLAGS) -Os -mlra -std=gnu11 -ffreestanding -fno-builtin -fno-common \
            -fno-jump-tables -fno-tree-loop-distribute-patterns \
            -fno-delete-null-pointer-checks -fno-strict-aliasing -Wall -Wextra \
            -I$(TOP)/include
# Line frequency of the mains the KW11-L line clock follows, as the kernel
# takes it at boot: 50 or 60.  Its seconds are counted in the clock's
# interrupts.  On a DECnet with a router, dnetd finds a wrong one by timing
# the hellos and corrects it, so one build does for both.
LINE_HZ ?= 60
KCFLAGS  := $(COMMON) -DLINE_HZ=$(LINE_HZ) -I$(TOP)/sys
