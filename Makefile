# ModestDresser build, test, audit, and release Makefile

VERSION := 1.0.2
BUILD_DIR := build
DIST_DIR := dist

# Prefer Homebrew LLVM / LLD on macOS when present; fall back to PATH (Linux / CI)
LLVM_PREFIX := $(shell [ -d /opt/homebrew/opt/llvm/bin ] && echo /opt/homebrew/opt/llvm/bin)
ifneq ($(LLVM_PREFIX),)
  CLANG ?= $(LLVM_PREFIX)/clang
else
  CLANG ?= clang
endif

LLD_BIN := $(shell if [ -x /opt/homebrew/opt/lld/bin/ld.lld ]; then echo /opt/homebrew/opt/lld/bin/ld.lld; \
                   elif [ -x /opt/homebrew/opt/llvm/bin/ld.lld ]; then echo /opt/homebrew/opt/llvm/bin/ld.lld; \
                   else echo ld.lld; fi)
LLD ?= $(LLD_BIN)
HOST_CC ?= clang
PYTHON  ?= python3

# Optional PS5 Payload SDK path (required for `make elf` and `make release`)
PS5_PAYLOAD_SDK ?=

HOOK_CFLAGS := --target=x86_64-unknown-freebsd11 \
               -O2 -std=c11 -Wall -Wextra -Werror -Wno-unused-function \
               -ffreestanding -fno-builtin -fno-stack-protector \
               -fno-asynchronous-unwind-tables -fno-unwind-tables \
               -fPIE -fvisibility=hidden -mcmodel=small -mno-red-zone \
               -Iinclude

HOST_TEST_CFLAGS := -O1 -g -std=c11 -Wall -Wextra -Werror \
                    -fsanitize=address,undefined -fno-omit-frame-pointer \
                    -Iinclude

.PHONY: all hook elf test test-c test-py audit release clean

all: hook

$(BUILD_DIR):
	@mkdir -p $(BUILD_DIR)

$(BUILD_DIR)/modest_policy.o: src/hook/modest_policy.c include/modest_policy.h include/modest_abi.h include/gtavi_offsets.h | $(BUILD_DIR)
	$(CLANG) $(HOOK_CFLAGS) -c $< -o $@

$(BUILD_DIR)/modest_hook.o: src/hook/modest_hook.c include/modest_policy.h include/modest_abi.h include/gtavi_offsets.h include/mature_hashes.h | $(BUILD_DIR)
	$(CLANG) $(HOOK_CFLAGS) -c $< -o $@

$(BUILD_DIR)/modest_hook_combined.o: $(BUILD_DIR)/modest_hook.o $(BUILD_DIR)/modest_policy.o
	$(LLD) -r $^ -o $@

$(BUILD_DIR)/modest_hook_blob.h: $(BUILD_DIR)/modest_hook_combined.o tools/gen_hook_blob.py
	$(PYTHON) tools/gen_hook_blob.py --input $< --output $@

hook: $(BUILD_DIR)/modest_hook_blob.h

$(BUILD_DIR)/ModestDresser.elf: src/daemon/modest_daemon.c $(BUILD_DIR)/modest_hook_blob.h include/modest_abi.h include/gtavi_offsets.h
	@if [ -z "$(PS5_PAYLOAD_SDK)" ] || [ ! -d "$(PS5_PAYLOAD_SDK)/target" ]; then \
		echo "ERROR: Set PS5_PAYLOAD_SDK=/path/to/ps5-payload-sdk to build the PS5 ELF." >&2; \
		exit 1; \
	fi
	$(CLANG) --target=x86_64-sie-ps5 \
		-fvisibility-nodllstorageclass=default \
		-isysroot "$(PS5_PAYLOAD_SDK)" \
		-isystem "$(PS5_PAYLOAD_SDK)/target/include" \
		-Iinclude -I$(BUILD_DIR) \
		-fno-stack-protector -fno-plt -femulated-tls \
		-O2 -std=gnu11 -Wall -Wextra -Werror \
		-c src/daemon/modest_daemon.c -o $(BUILD_DIR)/modest_daemon.o
	"$(PS5_PAYLOAD_SDK)/bin/prospero-lld" \
		-m elf_x86_64 -pie --eh-frame-hdr \
		-T "$(PS5_PAYLOAD_SDK)/ldscripts/elf_x86_64.x" \
		-L"$(PS5_PAYLOAD_SDK)/target/lib" \
		$(BUILD_DIR)/modest_daemon.o \
		"$(PS5_PAYLOAD_SDK)/target/lib/crt1.o" \
		-lkernel_web -lSceLibcInternal -lSceNet -lc \
		-o $@
	@$(PYTHON) -c 'import hashlib, zlib, pathlib; p=pathlib.Path("$@"); d=p.read_bytes(); print(f"Built {p}: {len(d)} bytes  crc32={zlib.crc32(d)&0xffffffff:08x}  sha256={hashlib.sha256(d).hexdigest()}")'

elf: $(BUILD_DIR)/ModestDresser.elf

$(BUILD_DIR)/test_policy: tests/test_policy.c src/hook/modest_policy.c include/modest_policy.h include/modest_abi.h include/gtavi_offsets.h include/mature_hashes.h | $(BUILD_DIR)
	$(HOST_CC) $(HOST_TEST_CFLAGS) tests/test_policy.c src/hook/modest_policy.c -o $@

test-c: $(BUILD_DIR)/test_policy
	./$(BUILD_DIR)/test_policy

test-py: hook
	$(PYTHON) -m unittest discover -s tests -v

test: test-c test-py

audit:
	$(PYTHON) -m unittest tests.test_build_and_audit.TestRepositoryAudit -v

release: elf test
	@mkdir -p $(DIST_DIR)/stage
	cp $(BUILD_DIR)/ModestDresser.elf $(DIST_DIR)/stage/ModestDresser.elf
	cp README.md LICENSE CHANGELOG.md $(DIST_DIR)/stage/
	$(PYTHON) -c 'import datetime, hashlib, json, pathlib; \
		elf = pathlib.Path("$(DIST_DIR)/stage/ModestDresser.elf"); \
		h = hashlib.sha256(elf.read_bytes()).hexdigest(); \
		pathlib.Path("$(DIST_DIR)/stage/SHA256SUMS.txt").write_text(f"{h}  ModestDresser.elf\n"); \
		meta = {"schema": 2, "kind": "local", "filename": "ModestDresser.elf", \
		        "installed_at": datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"), \
		        "origin": "release", "origin_detail": "v$(VERSION)"}; \
		pathlib.Path("$(DIST_DIR)/stage/meta.json").write_text(json.dumps(meta, indent=2) + "\n")'
	cd $(DIST_DIR)/stage && zip -q -r ../ModestDresser-v$(VERSION)-ps5.zip .
	rm -rf $(DIST_DIR)/stage
	@ls -lh $(DIST_DIR)/ModestDresser-v$(VERSION)-ps5.zip

clean:
	rm -rf $(BUILD_DIR) $(DIST_DIR) __pycache__ tools/__pycache__ tests/__pycache__
