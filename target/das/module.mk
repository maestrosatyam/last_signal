# das — Driver Advisory System (QNX, non-vital). See target/Makefile convention.
PROGRAMS   += das
das_SRCS   := das/das.c das/das_mlp.c plant/plant_model.c
das_LIBS   := -lm
