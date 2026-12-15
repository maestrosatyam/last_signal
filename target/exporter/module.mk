# exporter — trace rings -> NDJSON over TCP :9100 (QNX, non-vital). See target/Makefile convention.
PROGRAMS        += exporter
exporter_SRCS   := exporter/exporter.c dmi/ls_json.c plant/plant_model.c
exporter_LIBS   := -lsocket -lm
