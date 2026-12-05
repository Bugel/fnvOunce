# fnv-native: the native engine port (docs/PORT_PLAN.md) and the feasibility sample it grew from.
#   make test            x86_64: every test below
#   make test-a64        the same tests built for aarch64 Linux (clang) and run under qemu-aarch64
#                        (tools/a64_linux.sh fetches the sysroot and qemu into build/a64-linux first)
#   make aarch64         compile for the Switch 2 (devkitA64 GCC in the fnv-ounce container); NRO=1 also links the NRO
#   make lp64-oracle     the ORIGINAL decomp math compiled LP64, against the 32-bit run (feasibility study)
#
# Tests (each prints a summary line; any difference fails the build):
#   unit        hand-checked unit tests of the LP64 sample port (NiMatrix3, NiTransform, containers)
#   vectors     sample port vs the decomp's own bodies compiled as a freestanding i686 oracle (bit for bit)
#   jobs        the job system
#   bsbatch     the first engine slice (alpha-pass sort) vs the decomp's bodies, i686 oracle; also with 3 job workers
#   lifted      the first engine slice through its recomp hook vs the recompiled original (lifted from the player's
#               exe by fnv-web-recomp; skipped when that repo's shards are not on this machine)
DECOMP ?= ../fnv_decomp
RECOMP ?= ../fnv-web-recomp
B := build
ARCH ?= host

ifeq ($(ARCH),a64)
A64ROOT := $(abspath $(B)/a64-linux/root)
O := $(B)/a64l
CXX := clang++ --target=aarch64-linux-gnu --sysroot=$(A64ROOT) --gcc-toolchain=$(A64ROOT)/usr \
       -B$(A64ROOT)/usr/lib/gcc-cross/aarch64-linux-gnu/14 -L$(A64ROOT)/usr/lib/gcc-cross/aarch64-linux-gnu/14 \
       -isystem $(A64ROOT)/usr/aarch64-linux-gnu/include/c++/14 \
       -isystem $(A64ROOT)/usr/aarch64-linux-gnu/include/c++/14/aarch64-linux-gnu \
       -isystem $(A64ROOT)/usr/aarch64-linux-gnu/include -fuse-ld=lld -mcpu=cortex-a78c
AR := llvm-ar
RUN := $(A64ROOT)/usr/bin/qemu-aarch64 -L $(A64ROOT)/usr/aarch64-linux-gnu
else
O := $(B)/host
CXX ?= g++
AR ?= ar
RUN :=
endif

# -ffp-contract=off: aarch64 compilers fuse a*b+c into FMA by default, which changes float results vs the exe.
CXXFLAGS ?= -std=c++20 -O2 -g -Wall -Wextra -Wno-unused-parameter -ffp-contract=off
CPPFLAGS := -Iinclude
# guest-layout engine code reads guest memory through several types, as the recomp does
ENGINE_FLAGS := -fno-strict-aliasing -pthread

LIB_SRC := src/NiPoint3.cpp src/NiMatrix3.cpp src/NiTransform.cpp src/NiMath.cpp src/Memory.cpp src/NiBound.cpp src/fnv_ftz.cpp
# machine-verified auto-ports (tools/place_grind.py; generated, verified against the recomp's lifted code)
GRIND_SRC := $(wildcard src/grind/*.cpp)
LIB_SRC += $(GRIND_SRC)
LIB_OBJ := $(LIB_SRC:src/%.cpp=$(O)/%.o)
# guest-layout ports: hand-written leaves (src/guest/hand_*.cpp, the porting session's) and machine-generated ones
# (src/grind/guest/, tools/place_guest.py); each one verified against the lifted original by tools/guestoracle.py
GUEST_PORT_SRC := $(wildcard src/guest/hand_*.cpp) $(wildcard src/grind/guest/*.cpp)
ENGINE_SRC := src/engine/jobs.cpp src/guest/bsbatch_sort.cpp $(GUEST_PORT_SRC)
ENGINE_OBJ := $(ENGINE_SRC:src/%.cpp=$(O)/%.o)
HDRS := $(wildcard include/fnv/*.h include/fnvg/*.h)

ORACLE_FLAGS := -std=c++17 -O1 -ffp-contract=off -fno-math-errno -fno-exceptions -fno-rtti -w -I$(B) -Itests
ORACLE32 := clang++ --target=i686-linux-gnu -msse2 -mfpmath=sse -ffreestanding -nostdlib -static -fuse-ld=lld

# the lifted-code oracle: the recomp's headers, its shards (from the player's exe, on this machine only)
SHARDS := $(RECOMP)/out/recomp
LIFTED_FLAGS := -std=c++20 -O2 -g -w -fno-strict-aliasing -fwrapv -ffp-contract=off -pthread \
                -DFNV_GUEST_BASE_RUNTIME -DFNV_NO_IC -I$(RECOMP)/port/recomp -Iinclude -Ihook -Itests/lifted
LIFTED_COMMON := tests/lifted/lifted_rt.cpp hook/fnv_hook.cpp $(ENGINE_SRC)
LIFTED_DEPS := $(LIFTED_COMMON) $(HDRS) hook/fnv_hook.h tests/lifted/lifted_harness.h
# one check program per slice: the lifted originals it needs (=fo: the hooked one), its harness, its hook adapter
LIFTED_bsbatch_sort := 00b99a10=fo 00b99630 00b98b20
LIFTED_texstage := 00e89410=fo 00e89250 00e892d0 00e88930 00e910a0
LIFTED_cull := 00a59e00=fo 00c4ee90 00a694e0 00a5dbe0 0043d450 004b6100=orig 004b6160=orig 004b6190=orig 00a7fd90 00b4e490 00b4df80 0040ebd0 00404010 00c46f60 00c387f0 00c39270 0045bb20 00439e90 00439ef0 0049da80=orig 00416870 00b5f9b0 00c5b5d0 00c5b5a0
SLICES := bsbatch_sort texstage cull
.SECONDARY: $(SLICES:%=$(B)/lifted/%_bodies.cpp)

.PHONY: all test test-a64 unit vectors jobs bsbatch lifted lp64-oracle aarch64 a64-sysroot hooks clean
all: test

$(O)/%.o: src/%.cpp $(HDRS) src/detm_math.h
	@mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $(ENGINE_FLAGS) -c $< -o $@

$(O)/libfnvnative.a: $(LIB_OBJ)
	$(AR) rcs $@ $^

$(O)/libfnvengine.a: $(ENGINE_OBJ)
	$(AR) rcs $@ $^

# unit tests use libm; the vector comparison uses the deterministic backend shared with the oracle
$(O)/fnv_unit: tests/test_unit.cpp $(O)/libfnvnative.a $(O)/NiMathLibm.o
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -Itests $^ -o $@

$(O)/port_vectors: tests/port_vectors.cpp tests/vectors.h $(O)/libfnvnative.a $(O)/NiMathPortable.o
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -Itests tests/port_vectors.cpp $(O)/libfnvnative.a $(O)/NiMathPortable.o -o $@

$(O)/test_jobs: tests/test_jobs.cpp $(O)/libfnvengine.a
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $(ENGINE_FLAGS) $^ -o $@

$(O)/port_bsbatch: tests/port_bsbatch.cpp tests/vectors_bsbatch.h tests/vectors.h $(O)/libfnvengine.a
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $(ENGINE_FLAGS) -Itests tests/port_bsbatch.cpp $(O)/libfnvengine.a -o $@

# ---- 32-bit oracles: the decomp's own function bodies, extracted at build time (never committed)
$(B)/decomp_bodies.inc: tests/oracle/spec.txt tests/oracle/extract.py
	@mkdir -p $(B)
	python3 -I tests/oracle/extract.py $(DECOMP) tests/oracle/spec.txt $@

$(B)/decomp_bsbatch.inc: tests/oracle/spec_bsbatch.txt tests/oracle/extract.py
	@mkdir -p $(B)
	python3 -I tests/oracle/extract.py $(DECOMP) tests/oracle/spec_bsbatch.txt $@

$(B)/oracle32: tests/oracle/oracle.cpp tests/oracle/shim32.h tests/vectors.h src/detm_math.h $(B)/decomp_bodies.inc
	$(ORACLE32) $(ORACLE_FLAGS) $< -o $@

# the exe's x87 float expressions as the recomp models them: evaluated in double, rounded where stored
$(B)/oracle32_bsbatch: tests/oracle/oracle_bsbatch.cpp tests/oracle/shim32.h tests/vectors_bsbatch.h tests/vectors.h $(B)/decomp_bsbatch.inc
	$(ORACLE32) -ffp-eval-method=double -fno-threadsafe-statics $(ORACLE_FLAGS) $< -o $@

$(B)/oracle64: tests/oracle/oracle.cpp tests/oracle/shim32.h tests/vectors.h src/detm_math.h $(B)/decomp_bodies.inc
	clang++ -DORACLE_HOSTED $(ORACLE_FLAGS) $< -o $@

$(B)/oracle32.txt: $(B)/oracle32
	$< > $@

$(B)/oracle32_bsbatch.txt: $(B)/oracle32_bsbatch
	$< > $@

# ---- lifted-code oracle
$(B)/lifted/%_bodies.cpp: tests/lifted/extract_lifted.py $(wildcard $(SHARDS)/recomp_[0-9][0-9].cpp)
	python3 -I tests/lifted/extract_lifted.py $(SHARDS) $@ $(LIFTED_$*)

$(O)/check_%: $(B)/lifted/%_bodies.cpp tests/lifted/check_%.cpp hook/hook_%.cpp $(LIFTED_DEPS)
	@mkdir -p $(dir $@)
	$(CXX) $(LIFTED_FLAGS) $(B)/lifted/$*_bodies.cpp tests/lifted/check_$*.cpp hook/hook_$*.cpp $(LIFTED_COMMON) -o $@

# ---- running
unit: $(O)/fnv_unit
	$(RUN) $(O)/fnv_unit

vectors: $(B)/oracle32.txt $(O)/port_vectors
	$(RUN) $(O)/port_vectors > $(O)/port.txt
	python3 -I tests/compare.py $(B)/oracle32.txt $(O)/port.txt

jobs: $(O)/test_jobs
	$(RUN) $(O)/test_jobs

bsbatch: $(B)/oracle32_bsbatch.txt $(O)/port_bsbatch
	$(RUN) $(O)/port_bsbatch > $(O)/port_bsbatch.txt
	python3 -I tests/compare.py $(B)/oracle32_bsbatch.txt $(O)/port_bsbatch.txt
	$(RUN) $(O)/port_bsbatch --jobs 3 > $(O)/port_bsbatch_jobs.txt
	python3 -I tests/compare.py $(B)/oracle32_bsbatch.txt $(O)/port_bsbatch_jobs.txt

ifneq ($(wildcard $(SHARDS)/recomp_00.cpp),)
lifted: $(SLICES:%=$(O)/check_%)
	for s in $(SLICES); do $(RUN) $(O)/check_$$s && FNV_NATIVE_CHECK=1 $(RUN) $(O)/check_$$s || exit 1; done
else
lifted:
	@echo "lifted: skipped ($(SHARDS) has no shards; run fnv-web-recomp tools/recomp.py with your FalloutNV.exe)"
endif

test: unit vectors jobs bsbatch lifted

test-a64: | $(B)/a64-linux/root/usr/bin/qemu-aarch64
	$(MAKE) ARCH=a64 unit vectors jobs bsbatch lifted

$(B)/a64-linux/root/usr/bin/qemu-aarch64:
	tools/a64_linux.sh

a64-sysroot: $(B)/a64-linux/root/usr/bin/qemu-aarch64

# Same original source, compiled LP64: shows which functions the 32-bit assumptions break.
lp64-oracle: $(B)/oracle32 $(B)/oracle64
	$(B)/oracle32 > $(B)/oracle32.txt
	$(B)/oracle64 > $(B)/oracle64.txt
	-python3 -I tests/compare.py $(B)/oracle32.txt $(B)/oracle64.txt

# aarch64 (LP64) via devkitA64 + libnx in the fnv-ounce container (fnv-web-recomp/tools/switch2): every library and
# engine object; NRO=1 also links build/a64/fnv_native_tests.nro for the console.
aarch64:
	tools/build_aarch64.sh

# the hook manifest (addresses the recomp build gives to fnv-native), from the FNV_HOOK lines in hook/
hooks:
	python3 -I tools/hooks.py

clean:
	rm -rf $(B)/host $(B)/a64l $(B)/a64 $(B)/lifted $(B)/*.inc $(B)/*.txt $(B)/oracle32 $(B)/oracle32_bsbatch $(B)/oracle64
