CC      ?= cc
CFLAGS  ?= -O2 -std=c11 -Wall -Wextra -Werror -Iinclude
LDFLAGS ?=

BUILD   := build
APP     := $(BUILD)/check_cpu

SRCS    := src/cpu_level.c src/vec_lib.c src/main.c
OBJS    := $(BUILD)/cpu_level.o $(BUILD)/vec_lib.o $(BUILD)/main.o

all: $(APP)

$(BUILD)/%.o: src/%.c include/cpu_level.h include/vec_lib.h
	mkdir -p $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(APP): $(OBJS)
	$(CC) $(CFLAGS) $(OBJS) -o $@ -lm $(LDFLAGS)

# Shared-library form of the dispatched kernel (same objects, -fPIC).
$(BUILD)/libveclib.so: src/cpu_level.c src/vec_lib.c
	mkdir -p $(BUILD)
	$(CC) $(CFLAGS) -fPIC -shared $^ -o $@

lib: $(BUILD)/libveclib.so

run: $(APP)
	./$(APP)

test: $(APP)
	./$(APP)

# Demonstration of the other, loader-level mechanism discussed in the
# HN threads: build one libvec per level and let glibc's ld.so pick
# the highest supported glibc-hwcaps subdirectory (x86-64-v4, then
# v3, then v2, then the baseline). Only meaningful on x86-64 Linux
# with glibc; on this AArch64/Android host it explains and skips.
hwcaps-layout:
	@UNAME_M=$$(uname -m); \
	if [ "$$UNAME_M" != "x86_64" ]; then \
	  echo "hwcaps layout is an x86-64/glibc mechanism (host is $$UNAME_M)."; \
	  echo "On x86-64 Linux you would lay out, and ld.so --library-path searches in order:"; \
	  echo "  <libdir>/x86-64-v4/libvec.so   (-march=x86-64-v4 -mpclmul -maes ...)"; \
	  echo "  <libdir>/x86-64-v3/libvec.so   (-march=x86-64-v3 -mpclmul -maes)"; \
	  echo "  <libdir>/x86-64-v2/libvec.so   (-march=x86-64-v2 -mpclmul -maes)"; \
	  echo "  <libdir>/libvec.so             (baseline x86-64-v1)"; \
	  echo "Bionic (Android) has no glibc-hwcaps: use the in-process dispatch in vec_lib.c instead."; \
	else \
	  mkdir -p $(BUILD)/hwcaps/x86-64-v2 $(BUILD)/hwcaps/x86-64-v3 $(BUILD)/hwcaps/x86-64-v4; \
	  $(CC) $(CFLAGS) -fPIC -shared -march=x86-64-v2 src/vec_lib.c src/cpu_level.c -o $(BUILD)/hwcaps/x86-64-v2/libvec.so; \
	  $(CC) $(CFLAGS) -fPIC -shared -march=x86-64-v3 -mpclmul -maes src/vec_lib.c src/cpu_level.c -o $(BUILD)/hwcaps/x86-64-v3/libvec.so; \
	  $(CC) $(CFLAGS) -fPIC -shared -march=x86-64-v4 -mpclmul -maes src/vec_lib.c src/cpu_level.c -o $(BUILD)/hwcaps/x86-64-v4/libvec.so; \
	  echo "Built $(BUILD)/hwcaps/{x86-64-v2,x86-64-v3,x86-64-v4}/libvec.so"; \
	  echo "Check selection with: LD_LIBRARY_PATH=$(BUILD)/hwcaps ldd ./yourprog"; \
	fi

# Audit the libraries in use ($PREFIX/lib) against this CPU's capabilities.
# See docs/GGML_AND_EXEMPLARS.md and AUDIT.md.
audit:
	python3 tools/audit_libraries.py --out AUDIT.md

# ggml-style int8 dot compiled as generic-baseline NEON vs +dotprod (SDOT).
# AArch64 only; skipped elsewhere.
ggml-style-bench:
	@if [ "$$(uname -m)" != "aarch64" ]; then \
	  echo "ggml-style bench is AArch64-only (host: $$(uname -m))"; \
	else \
	  mkdir -p $(BUILD)/ggml-style && \
	  $(CC) -O3 -std=c11 -Wall -Wextra -march=armv8-a examples/ggml_style_int8_dot.c -o $(BUILD)/ggml-style/baseline && \
	  $(CC) -O3 -std=c11 -Wall -Wextra -march=armv8.2-a+dotprod examples/ggml_style_int8_dot.c -o $(BUILD)/ggml-style/dotprod && \
	  $(BUILD)/ggml-style/baseline && \
	  $(BUILD)/ggml-style/dotprod; \
	fi

# Option-B ggml benchmark: build generic+native llama-bench from the
# same llama.cpp commit, then run the interleaved comparison.
# See bench/RESULTS.md and scripts/run_benchmark.sh.
bench-build:
	./scripts/build_ggml_variants.sh

bench:
	./scripts/run_benchmark.sh

bench-allvariants:
	./scripts/build_ggml_allvariants.sh

# Mirror the Termux recipe flag combo (LTO+KleidiAI+all-variants+Vulkan+OpenCL)
bench-termuxsim:
	./scripts/build_termuxsim.sh

clean:
	rm -rf $(BUILD)

.PHONY: all lib run test hwcaps-layout audit ggml-style-bench bench-build bench bench-allvariants bench-termuxsim clean
