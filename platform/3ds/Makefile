#---------------------------------------------------------------------------------
# mkxp-z-3ds — build 3DS (jalon 0)
# Nécessite devkitARM + libctru (image Docker devkitpro/devkitarm).
#---------------------------------------------------------------------------------
ifeq ($(strip $(DEVKITARM)),)
$(error "DEVKITARM n'est pas défini. Utilise l'image devkitpro/devkitarm.")
endif

include $(DEVKITARM)/3ds_rules

TARGET          := mkxp-z-3ds
BUILD           := build
SOURCES         := source

APP_TITLE       := mkxp-z-3ds
APP_DESCRIPTION := RPG Maker XP/VX/Ace runner (WIP)
APP_AUTHOR      := Tsaef

LIBCTRU         ?= $(DEVKITPRO)/libctru
# Ruby cross-compilé par scripts/build-ruby.sh (dossier install/)
RUBY_DIR        ?= build/ruby/install
BUILD_ID        ?= $(shell echo $${GITHUB_SHA:-local} | cut -c1-7)
PORTLIBS        ?= $(DEVKITPRO)/portlibs/3ds
# SDL2 compilé par scripts/build-sdl2.sh
SDL2_DIR        ?= build/sdl2/install
TOOLS           := $(DEVKITPRO)/tools/bin

ARCH     := -march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft
CFLAGS   := -g -Wall -O2 -std=gnu11 -mword-relocations -ffunction-sections $(ARCH) \
            -D__3DS__ -DBUILD_ID=\"$(BUILD_ID)\" -Iruby-3ds/include -I$(RUBY_DIR)/include -I$(RUBY_DIR)/include/arm-eabi \
            -I$(SDL2_DIR)/include/SDL2 -I$(PORTLIBS)/include -I$(LIBCTRU)/include
CXXFLAGS := $(filter-out -std=gnu11,$(CFLAGS)) -fno-rtti -fno-exceptions -std=gnu++17
LDFLAGS  := -specs=3dsx.specs -g $(ARCH) -Wl,--wrap=fcntl -Wl,--wrap=abort -Wl,-Map,$(BUILD)/$(TARGET).map
RUBY_LIBS := $(RUBY_DIR)/lib/libruby-ext.a $(RUBY_DIR)/lib/libruby-static.a \
             $(wildcard $(RUBY_DIR)/lib/libenc.a $(RUBY_DIR)/lib/libtrans.a)
LIBS     := -Wl,--start-group $(RUBY_LIBS) $(SDL2_DIR)/lib/libSDL2.a -L$(PORTLIBS)/lib -lz -lcitro2d -lcitro3d \
            -L$(LIBCTRU)/lib -lctru -lm -Wl,--end-group

CFILES   := $(wildcard $(SOURCES)/*.c) ruby-3ds/ruby_3ds_compat.c
CPPFILES := $(wildcard $(SOURCES)/*.cpp)
OBJS     := $(patsubst %.c,$(BUILD)/%.o,$(notdir $(CFILES))) $(patsubst %.cpp,$(BUILD)/%.o,$(notdir $(CPPFILES)))
vpath %.c $(SOURCES) ruby-3ds
vpath %.cpp $(SOURCES)

.PHONY: all clean

all: $(TARGET).3dsx

$(BUILD):
	@mkdir -p $@

$(BUILD)/%.o: %.c | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/%.o: %.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/$(TARGET).elf: $(OBJS)
	$(CXX) $(LDFLAGS) $^ $(LIBS) -o $@

$(BUILD)/$(TARGET).smdh: | $(BUILD)
	$(TOOLS)/smdhtool --create "$(APP_TITLE)" "$(APP_DESCRIPTION)" "$(APP_AUTHOR)" \
		$(LIBCTRU)/default_icon.png $@

$(TARGET).3dsx: $(BUILD)/$(TARGET).elf $(BUILD)/$(TARGET).smdh
	$(TOOLS)/3dsxtool $< $@ --smdh=$(BUILD)/$(TARGET).smdh

clean:
	rm -f $(BUILD)/*.o $(BUILD)/*.elf $(BUILD)/*.map $(BUILD)/*.smdh $(TARGET).3dsx
