#---------------------------------------------------------------------------------
# fnv_native.nro: fnv-web-recomp's fast Switch 2 build (port/switch2/fnv_fast: -O2, GCC LTO) with fnv-native's hooks
# (docs/PORT_PLAN.md §3): the overlay shards from tools/build_hooked.py (build/recomp_hooked, the hooked originals
# renamed fo_), fnv-web-recomp's runtime and platform layer unchanged, and the hook adapters with the engine code they
# call. Built by tools/build_switch2.sh (it copies this file to build/switch2/ and runs it in the fnv-ounce container
# with fnv-web-recomp mounted read-only at /src and this repository at /native). Everything below the first block is
# fnv_fast's Makefile.
#---------------------------------------------------------------------------------
.SUFFIXES:

ifeq ($(strip $(DEVKITPRO)),)
$(error "Please set DEVKITPRO in your environment. export DEVKITPRO=<path to>/devkitpro")
endif

TOPDIR ?= $(CURDIR)
include $(DEVKITPRO)/libounce/switch2_rules

APP_TITLE	:=	Fallout NV (native port)
APP_AUTHOR	:=	buges85
APP_VERSION	:=	1.11
TARGET		:=	fnv_native
BUILD		:=	build
INCLUDES	:=

REPO	:=	/src
NATIVE	:=	/native
RECOMP	:=	$(NATIVE)/build/recomp_hooked
PORTSRC	:=	$(REPO)/port/recomp
VKD3D	:=	$(REPO)/local/dl/vkd3d/switch2/vkd3d-1.19

SOURCES	:=	$(RECOMP) $(PORTSRC) $(NATIVE)/hook $(NATIVE)/src/engine $(NATIVE)/src/guest
SHARDS	:=	$(notdir $(wildcard $(RECOMP)/recomp_[0-9][0-9].cpp))
PORT	:=	fnv_recomp_rt.cpp fnv_intrinsics.cpp pal_kernel.cpp native_math.cpp pal_fs_std.cpp pal_com.cpp pal_user.cpp \
			pal_input.cpp pal_start.cpp pal_dsound.cpp pal_d3d9.cpp pal_d3dx.cpp pal_dshow.cpp pal_bink.cpp \
			guest_heap.cpp host_posix.cpp host_window_switch2.cpp renderer_vk.cpp \
			fnv_hook.cpp jobs.cpp hook_bsbatch_sort.cpp bsbatch_sort.cpp hook_cull.cpp hook_texstage.cpp \
			hook_trianglesect.cpp hook_guest_ported.cpp hook_cloneobj_diag.cpp hook_shapecoll_guard.cpp \
			hook_havokevt_guard.cpp hook_hashfind_guard.cpp hook_memmgr.cpp
# every verified guest-layout hand port (their hook adapters are in hook_guest_ported.cpp / hook_trianglesect.cpp)
HANDSRC	:=	$(notdir $(wildcard $(NATIVE)/src/guest/hand_*.cpp))

OPT		?=	-O2 -flto=16
EXTRA	?=
export TSO	?=	1
ARCH	:=	$(SWITCH2_CPU) -mtp=soft -fPIE
CFLAGS	:=	$(OPT) -ffunction-sections -fdata-sections $(ARCH) -w \
			-fno-strict-aliasing -fwrapv -fno-delete-null-pointer-checks \
			-DFNV_GUEST_BASE_RUNTIME -DFNV_HAVE_VORBIS -DFNV_HAVE_MPG123 -DFNV_HAVE_FFMPEG -DFNV_TSO_BUILD=$(TSO) $(EXTRA)
CFLAGS	+=	$(INCLUDE) -D__SWITCH__ -I$(PORTSRC) -I$(VKD3D)/include -I$(NATIVE)/include -I$(NATIVE)/hook
CXXFLAGS	:= $(CFLAGS) -std=gnu++17
ASFLAGS	:=	$(ARCH)
LDFLAGS	=	-specs=$(DEVKITPRO)/libnx/switch.specs $(ARCH) $(OPT) -Wl,--gc-sections -Wl,-Map,$(notdir $*.map)
LIBS	:=	$(VKD3D)/.libs/libvkd3d-shader.a -lvulkan -lvorbisfile -lvorbis -logg -lmpg123 -lavformat -lavcodec -lswresample -lavutil -ldav1d -lbz2 -lz -lnx
LIBDIRS	:=	$(PORTLIBS) $(LIBNX)

ifneq ($(BUILD),$(notdir $(CURDIR)))
export OUTPUT	:=	$(CURDIR)/$(TARGET)
export TOPDIR	:=	$(CURDIR)
export VPATH	:=	$(SOURCES)
export DEPSDIR	:=	$(CURDIR)/$(BUILD)
export LD	:=	$(CXX)
export OFILES	:=	$(SHARDS:.cpp=.o) $(PORT:.cpp=.o) $(HANDSRC:.cpp=.o)
export INCLUDE	:=	$(foreach dir,$(LIBDIRS),-I$(dir)/include) -I$(CURDIR)/$(BUILD)
export LIBPATHS	:=	$(foreach dir,$(LIBDIRS),-L$(dir)/lib)
export APP_ICON	:=	$(CURDIR)/icon.jpg
export NROFLAGS	+=	--icon=$(APP_ICON) --nacp=$(CURDIR)/$(TARGET).nacp

.PHONY: $(BUILD) clean all
all: $(BUILD)
$(BUILD):
	@[ -n "$(SHARDS)" ] || { echo "no lifted shards in $(RECOMP): run tools/recomp.py first"; exit 1; }
	@[ -d $@ ] || mkdir -p $@
	@$(MAKE) --no-print-directory -C $(BUILD) -f $(CURDIR)/Makefile
clean:
	@rm -fr $(BUILD) $(TARGET).nro $(TARGET).nacp $(TARGET).elf
else
DEPENDS	:=	$(OFILES:.o=.d)
all	:	$(OUTPUT).nro
$(OUTPUT).nro	:	$(OUTPUT).elf $(OUTPUT).nacp
$(OUTPUT).elf	:	$(OFILES)
-include $(DEPENDS)
# x86 store order for the game's own code, the shards and the hand ports (fnv_recomp.h FNV_TSO_STORES): its spinlocks
# release with plain stores. `make TSO=0` builds without it.
ifeq ($(TSO),1)
recomp_%.o hand_%.o: CXXFLAGS += -DFNV_TSO_STORES
endif
endif
