.SUFFIXES:

ifeq ($(strip $(DEVKITARM)),)
$(error Set DEVKITARM to the devkitARM installation)
endif
include $(DEVKITARM)/ds_rules

TARGET := coastal-city-vitals-hud
BUILD := build
CITY_ASSETS ?= city-assets
CITY_MAP ?= city-assets/miami.bdae
CITY_LOD ?= city-assets/miami_lod.bdae
GAME_TITLE := Miami Street View
GAME_SUBTITLE1 := Health and pistol ammo
GAME_SUBTITLE2 := NitroFS streaming and LOD

ARCH := -march=armv5te -mtune=arm946e-s -mthumb
CFLAGS := $(ARCH) -O2 -Wall -Wextra -ffunction-sections -fdata-sections -DARM9 $(EXTRA_CPPFLAGS) $(INCLUDE)
CXXFLAGS = $(CFLAGS) -std=gnu++17 -fno-exceptions -fno-rtti
LDFLAGS := -specs=ds_arm9.specs $(ARCH) -Wl,--gc-sections
LIBS := -lfat -lnds9

ifneq ($(BUILD),$(notdir $(CURDIR)))
CITY_PACK := $(addprefix nitrofiles/city/,world.idx near.bin lod.bin textures.bin minimap.bin)
HUD_PACK := nitrofiles/hud/skin.bin
export OUTPUT := $(CURDIR)/$(TARGET)
export VPATH := $(CURDIR)/source
export DEPSDIR := $(CURDIR)/$(BUILD)
export NITRO_FILES := $(CURDIR)/nitrofiles
export NITRO_CITY := $(addprefix $(CURDIR)/,$(CITY_PACK))
export NITRO_HUD := $(CURDIR)/$(HUD_PACK)
export INCLUDE := -I$(LIBNDS)/include
export LIBPATHS := -L$(LIBNDS)/lib
export LD := $(CXX)
export OFILES := $(notdir $(patsubst %.cpp,%.o,$(wildcard source/*.cpp)))

.PHONY: all clean
all: $(CITY_PACK) $(HUD_PACK)
	@test -s nitrofiles/models/char_main_character.bdae || { echo "Missing nitrofiles/models/char_main_character.bdae"; exit 1; }
	@test -s nitrofiles/models/locomotion.bin || { echo "Build nitrofiles/models/locomotion.bin with tools/bake-avatar.cjs"; exit 1; }
	@test -s nitrofiles/models/taxi.bin || { echo "Build nitrofiles/models/taxi.bin with tools/bake-car.cjs"; exit 1; }
	@test -s nitrofiles/models/civilians.bin || { echo "Build nitrofiles/models/civilians.bin with tools/bake-crowd.cjs"; exit 1; }
	@test -s nitrofiles/models/sidearm.bin || { echo "Build nitrofiles/models/sidearm.bin with tools/bake-sidearm.cjs"; exit 1; }
	@test -s nitrofiles/models/speedboat.bin || { echo "Build nitrofiles/models/speedboat.bin with tools/bake-boat.cjs"; exit 1; }
	@test -s nitrofiles/models/helicopter.bin || { echo "Build nitrofiles/models/helicopter.bin with tools/bake-helicopter.cjs"; exit 1; }
	@test -s nitrofiles/models/motorcycle.bin || { echo "Build nitrofiles/models/motorcycle.bin with tools/bake-motorcycle.cjs"; exit 1; }
	@test -s nitrofiles/models/police.bin || { echo "Build nitrofiles/models/police.bin with tools/bake-car.cjs (police)"; exit 1; }
	@test -s nitrofiles/textures/char_all.tga -a -s nitrofiles/textures/props_alpha_02.tga || { echo "Missing original textures in nitrofiles/textures"; exit 1; }
	@mkdir -p $(BUILD)
	@$(MAKE) --no-print-directory -C $(BUILD) -f $(CURDIR)/Makefile
$(CITY_PACK) &: $(CITY_MAP) $(CITY_LOD) tools/index-city.cjs tools/read-city-lod.cjs tools/city-textures.cjs tools/minimap.cjs $(wildcard $(CITY_ASSETS)/*.tga $(CITY_ASSETS)/ocean_lo.bdae $(CITY_ASSETS)/minimap_map.bmp)
	node tools/index-city.cjs "$(CITY_MAP)" "$(CITY_LOD)" nitrofiles/city "$(CITY_ASSETS)"
$(HUD_PACK): tools/bake-hud.cjs tools/city-textures.cjs $(wildcard $(CITY_ASSETS)/huds.bmp $(CITY_ASSETS)/huds.bsprite $(CITY_ASSETS)/backgroundtex.tga)
	@mkdir -p nitrofiles/hud
	node tools/bake-hud.cjs "$(CITY_ASSETS)" "$@"
clean:
	@rm -f $(TARGET).nds $(TARGET).elf $(BUILD)/*.o $(BUILD)/*.d $(BUILD)/*.lst
else
$(OUTPUT).nds: $(OUTPUT).elf $(NITRO_CITY) $(NITRO_HUD) $(NITRO_FILES)/models/char_main_character.bdae $(NITRO_FILES)/models/locomotion.bin $(NITRO_FILES)/models/taxi.bin $(NITRO_FILES)/models/civilians.bin $(NITRO_FILES)/models/sidearm.bin $(NITRO_FILES)/models/speedboat.bin $(NITRO_FILES)/models/helicopter.bin $(NITRO_FILES)/models/motorcycle.bin $(NITRO_FILES)/models/police.bin $(NITRO_FILES)/textures/char_all.tga $(NITRO_FILES)/textures/props_alpha_02.tga
$(OUTPUT).elf: $(OFILES)
-include $(OFILES:.o=.d)
endif
