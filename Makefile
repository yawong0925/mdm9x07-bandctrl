# bandctl + bandweb build
# Target: Qualcomm MDM9x07 (ARM Cortex-A7). Static binaries, libc only.
CFLAGS ?= -O2 -Wall -Wextra
ARM_CC ?= arm-linux-gnueabihf-gcc
ARM_SOFT_CC ?= arm-linux-gnueabi-gcc

all: bandctl-x86_64 bandctl-arm bandweb-x86_64 bandweb-arm

bandctl-x86_64: src/bandctl.c
	$(CC) $(CFLAGS) -o $@ $<

bandctl-arm: src/bandctl.c
	$(ARM_CC) $(CFLAGS) -static -o $@ $<
	arm-linux-gnueabihf-strip $@ || true

bandctl-arm-softfloat: src/bandctl.c
	$(ARM_SOFT_CC) $(CFLAGS) -static -o $@ $<
	arm-linux-gnueabi-strip $@ || true

# PWA assets embedded into bandweb (regenerated when pwa/ changes)
src/bandweb_assets.h: pwa/index.html pwa/app.js pwa/styles.css \
		pwa/manifest.webmanifest pwa/icon.svg pwa/sw.js tools/embed_pwa.py
	python3 tools/embed_pwa.py

bandweb-x86_64: src/bandweb.c src/bandweb_assets.h
	$(CC) $(CFLAGS) -o $@ src/bandweb.c

bandweb-arm: src/bandweb.c src/bandweb_assets.h
	$(ARM_CC) $(CFLAGS) -static -o $@ src/bandweb.c
	arm-linux-gnueabihf-strip $@ || true

bandweb-arm-softfloat: src/bandweb.c src/bandweb_assets.h
	$(ARM_SOFT_CC) $(CFLAGS) -static -o $@ src/bandweb.c
	arm-linux-gnueabi-strip $@ || true

tests/mock_modem: tests/mock_modem.c
	$(CC) $(CFLAGS) -o $@ $<

test: bandctl-x86_64 tests/mock_modem
	./tests/run_tests.sh

clean:
	rm -f bandctl-x86_64 bandctl-arm bandctl-arm-softfloat \
		bandweb-x86_64 bandweb-arm bandweb-arm-softfloat tests/mock_modem

.PHONY: all test clean
