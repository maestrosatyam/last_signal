# devsim — HOST-ONLY dev harness (DEV ONLY — not QNX evidence).
#   make -C host/devsim          build ./devsim
#   make -C host/devsim test     build + run all platform host tests
#   make -C host/devsim run      serve http://127.0.0.1:8080 (run from repo root paths)
ROOT    := ../..
CC      ?= cc
CFLAGS  ?= -std=c11 -Wall -Wextra -Werror -O2 -g
CPPFLAGS += -D_POSIX_C_SOURCE=200809L
COMMON  := $(ROOT)/target/common/supervision.c $(ROOT)/target/common/ls_stats.c
PLAT    := $(ROOT)/target/plant/plant_model.c $(ROOT)/target/dmi/ls_json.c \
           $(ROOT)/target/dmi/lshttp.c $(ROOT)/target/das/das_mlp.c
HDRS    := $(wildcard $(ROOT)/target/common/*.h $(ROOT)/target/plant/*.h \
           $(ROOT)/target/dmi/*.h $(ROOT)/target/das/*.h)

all: devsim

devsim: devsim.c $(COMMON) $(PLAT) $(HDRS)
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ devsim.c $(COMMON) $(PLAT) -lm

T := tests/bin
$(T):
	mkdir -p $@
PTRK := $(ROOT)/target/plant/plant_track.c $(ROOT)/target/common/track.c $(ROOT)/target/common/supervision.c
$(T)/test_plant_model: $(ROOT)/target/plant/test_plant_model.c $(ROOT)/target/plant/plant_model.c $(PTRK) $(HDRS) | $(T)
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ $(ROOT)/target/plant/test_plant_model.c $(ROOT)/target/plant/plant_model.c $(PTRK) -lm
DMIS := $(ROOT)/target/dmi/ls_json.c $(ROOT)/target/dmi/lshttp.c $(ROOT)/target/dmi/dmi_core.c $(ROOT)/target/plant/plant_model.c
$(T)/test_dmi: $(ROOT)/target/dmi/test_dmi.c $(DMIS) $(HDRS) | $(T)
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ $(ROOT)/target/dmi/test_dmi.c $(DMIS) -lm
$(T)/test_das: $(ROOT)/target/das/test_das.c $(ROOT)/target/das/das_mlp.c $(ROOT)/target/plant/plant_model.c $(HDRS) | $(T)
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ $(ROOT)/target/das/test_das.c $(ROOT)/target/das/das_mlp.c $(ROOT)/target/plant/plant_model.c -lm

$(T)/exporter: $(ROOT)/target/exporter/exporter.c $(ROOT)/target/dmi/ls_json.c $(ROOT)/target/plant/plant_model.c $(ROOT)/target/common/ls_rt.c $(HDRS) | $(T)
	$(CC) $(CPPFLAGS) $(CFLAGS) -pthread -o $@ $(ROOT)/target/exporter/exporter.c $(ROOT)/target/dmi/ls_json.c $(ROOT)/target/plant/plant_model.c $(ROOT)/target/common/ls_rt.c -lm -lrt
$(T)/exporter_producer: $(ROOT)/target/exporter/test_exporter_producer.c $(ROOT)/target/common/ls_rt.c $(HDRS) | $(T)
	$(CC) $(CPPFLAGS) $(CFLAGS) -pthread -o $@ $(ROOT)/target/exporter/test_exporter_producer.c $(ROOT)/target/common/ls_rt.c -lrt

TESTS := $(T)/test_plant_model $(T)/test_dmi $(T)/test_das $(T)/exporter $(T)/exporter_producer
test: devsim $(TESTS)
	$(T)/test_plant_model $(ROOT)/target/plant/tracks
	$(T)/test_dmi
	$(T)/test_das $(ROOT)/host/das_train/heldout.csv
	bash tests/test_devsim.sh ./devsim
	bash $(ROOT)/target/exporter/test_exporter.sh $(T)/exporter $(T)/exporter_producer

run: devsim
	cd $(ROOT) && host/devsim/devsim --web host/web

clean:
	rm -rf devsim $(T)
.PHONY: all test run clean
