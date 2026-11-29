# Host-side unit tests for the pure-C components (no ESP-IDF required).
#   make -C test/host

CC      ?= cc
CFLAGS  ?= -std=c11 -Wall -Wextra -Werror -O1 -g
COMP    := ../../components

test: test_fan_curve
	./test_fan_curve

test_fan_curve: test_fan_curve.c $(COMP)/fan_curve/fan_curve.c $(COMP)/fan_curve/fan_curve.h
	$(CC) $(CFLAGS) -I$(COMP)/fan_curve -o $@ test_fan_curve.c $(COMP)/fan_curve/fan_curve.c -lm

clean:
	rm -f test_fan_curve

.PHONY: test clean
