.SUFFIXES:

ifeq ($(strip $(DEVKITARM)),)
$(error "Please set DEVKITARM in your environment.")
endif

TOPDIR ?= $(CURDIR)
include $(DEVKITARM)/3ds_rules

ifeq ($(HD),1)
TARGET   := ss3ds_hd
BUILD    := build_hd
EXTRA_CF := -DSS_HD
RSF      := cia/ss3ds_hd.rsf
ICON_ICN := cia/icon_hd.icn
else
TARGET   := ss3ds
BUILD    := build_sd
EXTRA_CF :=
RSF      := cia/ss3ds.rsf
ICON_ICN := cia/icon.icn
endif
SOURCES  := source
BANNER   := cia/banner.bnr

ARCH     := -march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft
CFLAGS   := -O2 -Wall -Wno-unused-function -Wno-unused-variable -mword-relocations -ffunction-sections -fno-strict-aliasing $(ARCH) $(INCLUDE) -D__3DS__ $(EXTRA_CF)
LDFLAGS  := -specs=3dsx.specs $(ARCH)
LIBS     := -lcitro2d -lcitro3d -lctru -lm

ifneq ($(BUILD),$(notdir $(CURDIR)))
export OUTPUT   := $(CURDIR)/$(TARGET)
export TOPDIR   := $(CURDIR)
export VPATH    := $(foreach dir,$(SOURCES),$(CURDIR)/$(dir))
export DEPSDIR  := $(CURDIR)/$(BUILD)
CFILES          := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.c)))
export OFILES   := $(CFILES:.c=.o)
export INCLUDE  := -I$(CURDIR)/$(SOURCES) -I$(CTRULIB)/include
export LIBPATHS := -L$(CTRULIB)/lib
export LD       := $(CC)

.PHONY: all cia clean host

all: $(BUILD)
	@$(MAKE) --no-print-directory -C $(BUILD) -f $(CURDIR)/Makefile

$(BUILD):
	@mkdir -p $@

cia: all
	@if [ ! -f $(BANNER) ] || [ ! -f $(ICON_ICN) ]; then \
		echo "Generating missing CIA banner/icons..."; \
		python3 tools/ss_build_banner.py --cia-dir cia; \
	fi
	@makerom -f cia -o $(TARGET).cia -elf $(TARGET).elf -rsf $(RSF) -icon $(ICON_ICN) -banner $(BANNER) -exefslogo -target t
	@echo built ... $(TARGET).cia

host:
	@gcc -O2 -Wall -Wno-unused-function -Wno-unused-variable -D__HOST__ -Ihost -Isource \
		host/host.c source/main.c source/inflate.c source/ss_lang.c source/ss_video.c source/ss_audio.c \
		-lm -o host/ss3ds_host
	@echo built ... host/ss3ds_host

clean:
	@rm -rf $(BUILD)/*.o $(BUILD)/*.d $(TARGET).elf $(TARGET).cia $(TARGET).3dsx
else
$(OUTPUT).elf : $(OFILES)
-include $(DEPSDIR)/*.d
endif
