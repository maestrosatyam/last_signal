# plant — SIMULATED train/track test bench (QNX). See target/Makefile convention.
PROGRAMS      += plant
plant_SRCS    := plant/plant.c plant/plant_model.c plant/plant_track.c
plant_LIBS    := -lm
