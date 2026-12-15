# Build the codelab programs with the QNX SDP 8.0 toolchain.
#   source ~/qnx800/qnxsdp-env.sh && make            (x86_64 QEMU target)
#   make VARIANT=gcc_ntoaarch64le                      (Raspberry Pi 5)
QCC     ?= qcc
VARIANT ?= gcc_ntox86_64
CFLAGS  ?= -O2 -Wall -std=gnu11
PROGS   := odo wheel loop display hog rogue

all: $(PROGS)

%: %.c cl_proto.h
	$(QCC) -V$(VARIANT) $(CFLAGS) -o $@ $<

clean:
	rm -f $(PROGS)

.PHONY: all clean
