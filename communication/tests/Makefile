CC ?= cc
CFLAGS ?= -std=c11 -Wall -Wextra -Werror -I../common
LDFLAGS ?= -lm

.PHONY: all test clean

all: test_packet

test_packet: test_packet.c ../common/packet.c ../common/packet.h
	$(CC) $(CFLAGS) -o $@ test_packet.c ../common/packet.c $(LDFLAGS)

test: test_packet
	./test_packet

clean:
	rm -f test_packet
