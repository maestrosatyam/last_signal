# LAST SIGNAL — target build.
#
#   make TARGET=host test                      portable modules + host unit tests (cc)
#   make TARGET=qnx ARCH=x86_64                all QNX programs   (qcc -Vgcc_ntox86_64)
#   make TARGET=qnx ARCH=aarch64le             all QNX programs   (qcc -Vgcc_ntoaarch64le)
#   make TARGET=qnx ARCH=x86_64 odo            one program
#   make clean
#
# Outputs: build/<arch>/<program>  (host: build/host/), objects in build/<arch>/obj/.
#
# PER-DIRECTORY CONVENTION (how to add a program — no edit to this file needed):
#   Create target/<prog>/module.mk containing
#       PROGRAMS     += <prog>
#       <prog>_SRCS  := <prog>/main.c <prog>/other.c   # paths relative to target/
#       <prog>_LIBS  :=                                # optional, e.g. -lsocket -lm
#       <prog>_CFLAGS :=                               # optional extra flags
#   Every program links all common/*.c objects. Programs are built only for
#   TARGET=qnx. Portable logic belongs in common/ with a host test in ../tests/
#   (tests/test_<name>.c is discovered automatically and linked with libls.a).
#
# Rules: -Wall -Wextra -Werror everywhere (override with WERROR= when bringing
# up a new toolchain, never to ship). Respect the laptop heavy-job lock for big
# builds (ops/lock.py); MAKEFLAGS=-j1 is the house default.

TARGET ?= host
ARCH   ?= x86_64
WERROR ?= -Werror

COMMON_SRCS := $(wildcard common/*.c)
COMMON_HDRS := $(wildcard common/*.h)
TEST_DIR    := ../tests
TEST_SRCS   := $(wildcard $(TEST_DIR)/test_*.c)

PROGRAMS :=
include $(wildcard */module.mk)

ifeq ($(TARGET),host)
  CC      ?= cc
  OUT     := build/host
  CFLAGS  := -std=c11 -O2 -g -Wall -Wextra $(WERROR) -D_POSIX_C_SOURCE=200809L -Icommon -pthread
  LDLIBS  := -pthread
else ifeq ($(TARGET),qnx)
  ifeq ($(ARCH),x86_64)
    QCCV := gcc_ntox86_64
  else ifeq ($(ARCH),aarch64le)
    QCCV := gcc_ntoaarch64le
  else
    $(error ARCH must be x86_64 or aarch64le)
  endif
  CC      := qcc -V$(QCCV)
  OUT     := build/$(ARCH)
  CFLAGS  := -std=gnu11 -O2 -g -Wall -Wextra $(WERROR) -D_QNX_SOURCE -Icommon
  LDLIBS  :=
else
  $(error TARGET must be host or qnx)
endif

OBJ := $(OUT)/obj
LIB := $(OUT)/libls.a
COMMON_OBJS := $(patsubst common/%.c,$(OBJ)/common/%.o,$(COMMON_SRCS))

.PHONY: all test lib clean programs $(PROGRAMS)

ifeq ($(TARGET),host)
all: lib $(patsubst $(TEST_DIR)/%.c,$(OUT)/tests/%,$(TEST_SRCS))
else
all: programs
endif

lib: $(LIB)

$(LIB): $(COMMON_OBJS)
	@mkdir -p $(dir $@)
	rm -f $@
	$(AR) rcs $@ $^

$(OBJ)/%.o: %.c $(COMMON_HDRS)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $($(firstword $(subst /, ,$*))_CFLAGS) -c $< -o $@

# ---- host unit tests -------------------------------------------------------
$(OUT)/tests/%: $(TEST_DIR)/%.c $(LIB) $(COMMON_HDRS) $(TEST_DIR)/ls_test.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -I$(TEST_DIR) -DLS_EXAMPLE_TRACK='"$(abspath common/track_example.txt)"' \
	    $< $(LIB) $(LDLIBS) -o $@

test:
ifeq ($(TARGET),host)
	@$(MAKE) --no-print-directory TARGET=host all
	@fail=0; n=0; for t in $(patsubst $(TEST_DIR)/%.c,$(OUT)/tests/%,$(TEST_SRCS)); do \
	    n=$$((n+1)); ./$$t || fail=$$((fail+1)); done; \
	    if [ $$fail -eq 0 ]; then echo "ALL HOST TESTS PASSED ($$n suites, host Linux)"; \
	    else echo "HOST TESTS FAILED: $$fail of $$n suites"; exit 1; fi
else
	@echo "test: host unit tests run with TARGET=host; on-target checks are scripts in tests/target/"; exit 1
endif

# ---- QNX programs ------------------------------------------------------------
programs: $(PROGRAMS)

define PROG_template
$(1): $(OUT)/$(1)
$(OUT)/$(1): $$(patsubst %.c,$(OBJ)/%.o,$$($(1)_SRCS)) $(COMMON_OBJS)
	@mkdir -p $$(dir $$@)
	$(CC) $(CFLAGS) $$^ $$($(1)_LIBS) $(LDLIBS) -o $$@
endef
$(foreach p,$(PROGRAMS),$(eval $(call PROG_template,$(p))))

clean:
	rm -rf build
