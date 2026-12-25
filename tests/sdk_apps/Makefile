# SPDX-License-Identifier: Apache-2.0
#
# Link the sample applications of the open Telink SDK with a stack archive.
# The SDK checkout is only read; everything is written below OUT.
#
#   make -j8 SDK=<tl_zigbee_sdk> TC32=<toolchain> LIBS=<dir with libzb_*.a> OUT=<dir>
#
# Objects do not depend on LIBS, so use one OUT/obj for several archives:
# NAME distinguishes the images (OUT/<app>-<NAME>.bin).
APPS := sampleGW sampleLight sampleSwitch sampleContactSensor
NAME ?= new
CHANNEL_DEFS ?=
# PROBE=1 links probe.c in; give such images a NAME that ends in -probe.
PROBE ?=
PROBE_SRC := $(dir $(lastword $(MAKEFILE_LIST)))probe.c
PROBE_LD := $(if $(PROBE),--wrap=zdo_init --wrap=zdo_ssInfoSaveToFlash)
# CHIP=826x builds for the TLSR8269; LIBS must be built with -DZB_CHIP=826x.
CHIP ?= 8258
ifeq ($(CHIP),8258)
CHIP_DEF := -DMCU_CORE_8258=1
STARTUP_DEF := -DMCU_STARTUP_8258=1
OTHER_CHIPS := 826x
else ifeq ($(CHIP),826x)
CHIP_DEF := -DMCU_CORE_826x=1 -DCHIP_8269=1
STARTUP_DEF :=
OTHER_CHIPS := 8258
else
$(error CHIP must be 8258 or 826x)
endif

ifeq ($(and $(SDK),$(TC32),$(LIBS),$(OUT)),)
$(error Set SDK, TC32, LIBS and OUT)
endif

# Where NV starts on a 512K flash (drv_nv.h): the first writes erase an image
# that reaches it.
FLASH_LIMIT ?= 212992

CC := $(TC32)/bin/tc32-elf-gcc
LD := $(TC32)/bin/tc32-elf-ld
OBJCOPY := $(TC32)/bin/tc32-elf-objcopy

sampleGW_DEF := COORDINATOR=1 __PROJECT_TL_GW__=1
sampleGW_LIB := zb_coordinator drivers_$(CHIP) firmware_encrypt
sampleLight_DEF := ROUTER=1 __PROJECT_TL_DIMMABLE_LIGHT__=1
sampleLight_LIB := zb_router drivers_$(CHIP) soft-fp
sampleSwitch_DEF := END_DEVICE=1 __PROJECT_TL_SWITCH__=1
sampleSwitch_LIB := zb_ed drivers_$(CHIP)
sampleContactSensor_DEF := END_DEVICE=1 __PROJECT_TL_CONTACT_SENSOR__=1
sampleContactSensor_LIB := zb_ed drivers_$(CHIP)

COMMON := $(shell cd $(SDK) && find apps/common proj zigbee zbhci platform \
	\( -name '*.c' -o -name '*.S' \) | grep -vE \
	'^platform/(chip_($(OTHER_CHIPS)|8278|b9|tl)|boot/($(OTHER_CHIPS)|8278|b9|tl)|riscv)|b91|b92|tl[37]2')

INC := platform platform/tc32 proj/common proj zigbee/common/includes \
	zigbee/zbapi zigbee/bdb/includes zigbee/gp zigbee/zcl zigbee/ota \
	zigbee/wwah zbhci
# ABI= builds without them; the libraries in LIBS must be built the same way.
ABI ?= -fpack-struct -fshort-enums -fshort-wchar
CFLAGS := -O2 -ffunction-sections -fdata-sections $(ABI) \
	-finline-small-functions -std=gnu99 -fms-extensions -w \
	$(CHIP_DEF) $(CHANNEL_DEFS)

all: $(APPS:%=$(OUT)/%-$(NAME).bin)

define APP
$(1)_SRC := $(COMMON) $$(shell cd $(SDK) && find apps/$(1) -name '*.c')
$(1)_OBJ := $$(addprefix $(OUT)/obj/$(1)/,$$(addsuffix .o,$$($(1)_SRC)))
$(1)_FLAGS := $(CFLAGS) $$(addprefix -D,$$($(1)_DEF)) \
	-I$(SDK)/apps/common -I$(SDK)/apps/$(1) $(addprefix -I$(SDK)/,$(INC))

$(OUT)/obj/$(1)/%.c.o: $(SDK)/%.c
	@mkdir -p $$(@D)
	@$(CC) $$($(1)_FLAGS) -c $$< -o $$@
$(OUT)/obj/$(1)/%.S.o: $(SDK)/%.S
	@mkdir -p $$(@D)
	@$(CC) $$($(1)_FLAGS) $(STARTUP_DEF) -c $$< -o $$@

$(OUT)/obj/$(1)/probe.o: $(PROBE_SRC)
	@mkdir -p $$(@D)
	@$(CC) $$($(1)_FLAGS) -c $$< -o $$@

$(OUT)/$(1)-$(NAME).elf: $$($(1)_OBJ) $(if $(PROBE),$(OUT)/obj/$(1)/probe.o) $(wildcard $(LIBS)/libzb_*.a)
	@$(LD) --gc-sections $(PROBE_LD) -T $(SDK)/platform/boot/$(CHIP)/boot_$(CHIP).link -Map $$@.map \
		-L$(LIBS) -L$(SDK)/platform/lib -L$(SDK)/platform/tc32 -o $$@ \
		$$($(1)_OBJ) $(if $(PROBE),$(OUT)/obj/$(1)/probe.o) $$(addprefix -l,$$($(1)_LIB)) \
		$$$$($(CC) -print-libgcc-file-name)
endef
$(foreach a,$(APPS),$(eval $(call APP,$(a))))

%.bin: %.elf
	@$(OBJCOPY) -O binary $< $@.tmp
	@test $$(wc -c < $@.tmp) -le $(FLASH_LIMIT) || \
		{ echo "$@.tmp reaches the NV area: it does not fit" >&2; exit 1; }
	@mv $@.tmp $@
	@echo $@

.SECONDARY:
.PHONY: all
