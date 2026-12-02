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
TOOLS           := $(DEVKITPRO)/tools/bin

ARCH     := -march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft
CFLAGS   := -g -Wall -O2 -mword-relocations -ffunction-sections $(ARCH) \
            -D__3DS__ -I$(LIBCTRU)/include
CXXFLAGS := $(CFLAGS) -fno-rtti -fno-exceptions -std=gnu++17
LDFLAGS  := -specs=3dsx.specs -g $(ARCH) -Wl,-Map,$(BUILD)/$(TARGET).map
LIBS     := -L$(LIBCTRU)/lib -lctru -lm

CFILES   := $(wildcard $(SOURCES)/*.c)
CPPFILES := $(wildcard $(SOURCES)/*.cpp)
OBJS     := $(CFILES:$(SOURCES)/%.c=$(BUILD)/%.o) $(CPPFILES:$(SOURCES)/%.cpp=$(BUILD)/%.o)

.PHONY: all clean

all: $(TARGET).3dsx

$(BUILD):
	@mkdir -p $@

$(BUILD)/%.o: $(SOURCES)/%.c | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/%.o: $(SOURCES)/%.cpp | $(BUILD)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD)/$(TARGET).elf: $(OBJS)
	$(CXX) $(LDFLAGS) $^ $(LIBS) -o $@

$(BUILD)/$(TARGET).smdh: | $(BUILD)
	$(TOOLS)/smdhtool --create "$(APP_TITLE)" "$(APP_DESCRIPTION)" "$(APP_AUTHOR)" \
		$(LIBCTRU)/default_icon.png $@

$(TARGET).3dsx: $(BUILD)/$(TARGET).elf $(BUILD)/$(TARGET).smdh
	$(TOOLS)/3dsxtool $< $@ --smdh=$(BUILD)/$(TARGET).smdh

clean:
	rm -rf $(BUILD) $(TARGET).3dsx
