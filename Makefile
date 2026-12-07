# SPDX-License-Identifier: MIT
.PHONY: all build test clean

NCPU := $(shell sysctl -n hw.ncpu 2>/dev/null || nproc)
GMAKE := $(shell command -v gmake 2>/dev/null || echo $(MAKE))
export PATH := /opt/homebrew/opt/rustup/bin:$(HOME)/.cargo/bin:$(PATH)

all: build

build:
	cp src/bootmenu.c runtime/src/bootmenu.c
	cp src/bootmenu.h runtime/src/bootmenu.h
	$(GMAKE) -C runtime -j$(NCPU) USE_CLANG=1 CHAINLOADING=1 ESP_STAGE2=1 build/aura.bin
	mkdir -p build
	cp runtime/build/aura.bin build/ghidora.bin
	@ls -lh build/ghidora.bin

test:
	PYTHONPATH=. python3 -m unittest tests/test_ghidora_validate.py tests/test_esp_transaction.py tests/test_ghidora_compose.py -v

clean:
	$(GMAKE) -C runtime clean
	rm -rf build
