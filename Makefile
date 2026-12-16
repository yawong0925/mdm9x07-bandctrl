# bandctl build
# Target: Qualcomm MDM9x07 (ARM Cortex-A7). Static binary, libc only.
CFLAGS ?= -O2 -Wall -Wextra
ARM_CC ?= arm-linux-gnueabihf-gcc

all: bandctl-x86_64 bandctl-arm

bandctl-x86_64: src/bandctl.c
	$(CC) $(CFLAGS) -o $@ $<

bandctl-arm: src/bandctl.c
	$(ARM_CC) $(CFLAGS) -static -o $@ $<
	arm-linux-gnueabihf-strip $@ || true

tests/mock_modem: tests/mock_modem.c
	$(CC) $(CFLAGS) -o $@ $<

test: bandctl-x86_64 tests/mock_modem
	./tests/run_tests.sh

clean:
	rm -f bandctl-x86_64 bandctl-arm tests/mock_modem

.PHONY: all test clean
