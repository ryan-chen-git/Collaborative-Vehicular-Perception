CC ?= cc
COMMON := ../common
KEYS := ../keys
MONO := $(COMMON)/third_party/monocypher

# Host tests use committed DEV-ONLY keys via CVP_ALLOW_DEV_KEYS.
CFLAGS ?= -std=c11 -Wall -Wextra -Werror -I$(COMMON) -I$(KEYS) -DCVP_ALLOW_DEV_KEYS=1
LDFLAGS ?= -lm

CRYPTO_SRCS := \
	$(COMMON)/packet.c \
	$(COMMON)/crypto.c \
	$(COMMON)/crypto_metrics.c \
	$(COMMON)/replay.c \
	$(COMMON)/trusted_keys.c \
	$(MONO)/monocypher.c \
	$(MONO)/monocypher-ed25519.c

.PHONY: all test clean

all: test_packet test_auth

test_packet: test_packet.c $(COMMON)/packet.c $(COMMON)/packet.h $(COMMON)/pi_link.c $(COMMON)/pi_link.h
	$(CC) $(CFLAGS) -o $@ test_packet.c $(COMMON)/packet.c $(COMMON)/pi_link.c $(LDFLAGS)

test_auth: test_auth.c $(CRYPTO_SRCS) $(COMMON)/packet.h
	$(CC) $(CFLAGS) -o $@ test_auth.c $(CRYPTO_SRCS) $(LDFLAGS)

test: test_packet test_auth
	./test_packet
	./test_auth

clean:
	rm -f test_packet test_auth
