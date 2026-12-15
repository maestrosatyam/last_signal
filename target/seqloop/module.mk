# seqloop — see target/Makefile for the per-directory convention.
# Links the REAL advisor (das/das_mlp.c + plant/plant_model.c route data), PR-5.
PROGRAMS     += seqloop
seqloop_SRCS := seqloop/seqloop.c seqloop/das_stub.c das/das_mlp.c plant/plant_model.c
seqloop_LIBS := -lsocket -lm
seqloop_CFLAGS  :=
