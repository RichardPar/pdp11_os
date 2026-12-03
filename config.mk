# Build configuration.  Override on the command line or in config.local.mk.
CROSS ?= $(TOP)/toolchain/bin/pdp11-aout-
SIMH  ?= $(TOP)/../open-simh-simh-87eb7d5/BIN/pdp11
-include $(TOP)/config.local.mk

CC := $(CROSS)gcc
AS := $(CROSS)as
LD := $(CROSS)ld

AR := $(CROSS)ar

CPUFLAGS := -msplit -msoft-float
COMMON   := $(CPUFLAGS) -Os -std=gnu11 -ffreestanding -fno-builtin -fno-common \
            -fno-jump-tables -fno-tree-loop-distribute-patterns \
            -fno-delete-null-pointer-checks -fno-strict-aliasing -Wall -Wextra \
            -I$(TOP)/include
KCFLAGS  := $(COMMON) -I$(TOP)/sys
