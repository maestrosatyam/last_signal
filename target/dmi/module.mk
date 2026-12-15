# dmi — driver display gateway (QNX, non-vital). See target/Makefile convention.
PROGRAMS   += dmi
dmi_SRCS   := dmi/dmi.c dmi/dmi_core.c dmi/ls_json.c dmi/lshttp.c plant/plant_model.c
dmi_LIBS   := -lsocket -lm
