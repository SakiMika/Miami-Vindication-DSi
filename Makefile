.SUFFIXES:

ifeq ($(strip $(DEVKITARM)),)
$(error Set DEVKITARM to the devkitARM installation)
endif
include $(DEVKITARM)/ds_rules

TARGET := miami-dsi
BUILD := build
CITY_ASSETS ?= city-assets
CITY_MAP ?= city-assets/miami.bdae
CITY_LOD ?= city-assets/miami_lod.bdae
FFMPEG ?= ffmpeg
GAME_TITLE := Miami Street View
GAME_SUBTITLE1 := Free roam
GAME_SUBTITLE2 := NitroFS streaming and LOD

ARCH := -march=armv5te -mtune=arm946e-s -mthumb
CFLAGS := $(ARCH) -O2 -Wall -Wextra -ffunction-sections -fdata-sections -DARM9 $(EXTRA_CPPFLAGS) $(INCLUDE)
CXXFLAGS = $(CFLAGS) -std=gnu++17 -fno-exceptions -fno-rtti
LDFLAGS := -specs=ds_arm9.specs $(ARCH) -Wl,--gc-sections
LIBS := -lfat -lnds9

ifneq ($(BUILD),$(notdir $(CURDIR)))
CITY_PACK := $(addprefix nitrofiles/city/,world.idx near.bin lod.bin textures.bin minimap.bin)
HUD_PACK := nitrofiles/hud/skin.bin
AVATAR_PACK := nitrofiles/models/locomotion.bin
WEAPON_FX_PACK := nitrofiles/models/weapon-fire.bin
MEDKIT_PACK := nitrofiles/models/medkit.bin
ROADS_PACK := nitrofiles/city/roads.bin
ROADBLOCKS_PACK := nitrofiles/city/roadblocks.bin
HOSPITAL_PACK := nitrofiles/city/hospital.bin
MISSION_INDEX := $(addprefix nitrofiles/mission-index/,Missions.gmap ch1.english ch1.character ch2.english ch3.english ch4.english ch5.english chr.english chx.english allscripts_pyarray.bin)
MISSION_SCRIPTS := nitrofiles/mission-index/scripts.idx
OPENING_TEXT := nitrofiles/mission-index/opening.idx
OPENING_VOICES := nitrofiles/mission-index/opening-voices.bin
OPENING_OGG := $(foreach line,00 01 02 03 04 05 06 07 08,$(CITY_ASSETS)/cin_CH1_M00_TEXT_$(line).ogg)
ROSTER_PACK := nitrofiles/roster/models.bin nitrofiles/roster/rail.bin nitrofiles/roster/spawns.bin
export OUTPUT := $(CURDIR)/$(TARGET)
export VPATH := $(CURDIR)/source
export DEPSDIR := $(CURDIR)/$(BUILD)
export NITRO_FILES := $(CURDIR)/nitrofiles
export NITRO_CITY := $(addprefix $(CURDIR)/,$(CITY_PACK))
export NITRO_HUD := $(CURDIR)/$(HUD_PACK)
export NITRO_WEAPON_FX := $(CURDIR)/$(WEAPON_FX_PACK)
export NITRO_MEDKIT := $(CURDIR)/$(MEDKIT_PACK)
export NITRO_ROADS := $(CURDIR)/$(ROADS_PACK)
export NITRO_ROADBLOCKS := $(CURDIR)/$(ROADBLOCKS_PACK)
export NITRO_HOSPITAL := $(CURDIR)/$(HOSPITAL_PACK)
export NITRO_MISSION_INDEX := $(addprefix $(CURDIR)/,$(MISSION_INDEX) $(MISSION_SCRIPTS) $(OPENING_TEXT) $(OPENING_VOICES))
export NITRO_ROSTER := $(addprefix $(CURDIR)/,$(ROSTER_PACK))
export INCLUDE := -I$(LIBNDS)/include
export LIBPATHS := -L$(LIBNDS)/lib
export LD := $(CXX)
export OFILES := $(notdir $(patsubst %.cpp,%.o,$(wildcard source/*.cpp)))

.PHONY: all clean
all: $(CITY_PACK) $(HUD_PACK) $(AVATAR_PACK) $(WEAPON_FX_PACK) $(MEDKIT_PACK) $(ROADS_PACK) $(ROADBLOCKS_PACK) $(HOSPITAL_PACK) $(ROSTER_PACK) $(MISSION_INDEX) $(MISSION_SCRIPTS) $(OPENING_TEXT) $(OPENING_VOICES)
	@test ! -e nitrofiles/missions || { echo "Use a fresh source folder. Old mission packs would be included in NitroFS."; exit 1; }
	@test -s nitrofiles/models/char_main_character.bdae || { echo "Missing nitrofiles/models/char_main_character.bdae"; exit 1; }
	@test -s nitrofiles/models/locomotion.bin || { echo "Build nitrofiles/models/locomotion.bin with tools/bake-avatar.cjs"; exit 1; }
	@test -s nitrofiles/models/taxi.bin || { echo "Build nitrofiles/models/taxi.bin with tools/bake-car.cjs"; exit 1; }
	@test -s nitrofiles/models/civilians.bin || { echo "Build nitrofiles/models/civilians.bin with tools/bake-crowd.cjs"; exit 1; }
	@test -s nitrofiles/models/speedboat.bin || { echo "Build nitrofiles/models/speedboat.bin with tools/bake-boat.cjs"; exit 1; }
	@test -s nitrofiles/models/helicopter.bin || { echo "Build nitrofiles/models/helicopter.bin with tools/bake-helicopter.cjs"; exit 1; }
	@test -s nitrofiles/models/motorcycle.bin || { echo "Build nitrofiles/models/motorcycle.bin with tools/bake-motorcycle.cjs"; exit 1; }
	@test -s nitrofiles/models/police.bin || { echo "Build nitrofiles/models/police.bin with tools/bake-car.cjs (police)"; exit 1; }
	@test -s nitrofiles/textures/char_all.tga -a -s nitrofiles/textures/props_alpha_02.tga || { echo "Missing original textures in nitrofiles/textures"; exit 1; }
	@mkdir -p $(BUILD)
	@$(MAKE) --no-print-directory -C $(BUILD) -f $(CURDIR)/Makefile
$(CITY_PACK) &: $(CITY_MAP) $(CITY_LOD) tools/index-city.cjs tools/read-city-lod.cjs tools/city-textures.cjs tools/minimap.cjs tools/world-origin.cjs tools/roster-bdae.cjs tools/character-rig.cjs tools/bdae-source.cjs $(wildcard $(CITY_ASSETS)/*.tga $(CITY_ASSETS)/ocean_lo.bdae $(CITY_ASSETS)/miami_water.bdae $(CITY_ASSETS)/minimap_map.bmp)
	node tools/index-city.cjs "$(CITY_MAP)" "$(CITY_LOD)" nitrofiles/city "$(CITY_ASSETS)"
$(HUD_PACK): tools/bake-hud.cjs tools/city-textures.cjs $(wildcard $(CITY_ASSETS)/huds.bmp $(CITY_ASSETS)/huds.bsprite $(CITY_ASSETS)/backgroundtex.tga)
	@mkdir -p nitrofiles/hud
	node tools/bake-hud.cjs "$(CITY_ASSETS)" "$@"
$(AVATAR_PACK): nitrofiles/models/char_main_character.bdae nitrofiles/textures/char_all.tga tools/bake-avatar.cjs tools/bdae-source.cjs tools/character-rig.cjs tools/simplify-mesh.cjs tools/city-textures.cjs $(wildcard $(CITY_ASSETS)/anim_ingame.bdae)
	node tools/bake-avatar.cjs "$<" "$(CITY_ASSETS)/anim_ingame.bdae" nitrofiles/textures/char_all.tga "$@"
$(WEAPON_FX_PACK): tools/bake-weapon-fx.cjs tools/city-textures.cjs $(wildcard $(CITY_ASSETS)/fire.tga $(CITY_ASSETS)/smoke.tga)
	node tools/bake-weapon-fx.cjs "$(CITY_ASSETS)" "$@"
$(MEDKIT_PACK): tools/bake-medkit.cjs tools/world-prop.cjs tools/city-textures.cjs $(wildcard $(CITY_ASSETS)/col_health_crate.bdae $(CITY_ASSETS)/prop_gun_col.tga)
	@mkdir -p nitrofiles/models
	node tools/bake-medkit.cjs "$(CITY_ASSETS)" "$@"
$(ROADS_PACK): nitrofiles/city/world.idx nitrofiles/city/near.bin tools/bake-roads.cjs tools/road-collision.cjs tools/city-textures.cjs $(wildcard $(CITY_ASSETS)/minimap_map.bmp)
	node tools/bake-roads.cjs "$(CITY_ASSETS)" nitrofiles/city "$@"
$(ROADBLOCKS_PACK): $(ROADS_PACK) nitrofiles/city/world.idx nitrofiles/city/near.bin tools/bake-roadblocks.cjs tools/road-collision.cjs tools/gmap.cjs tools/world-origin.cjs $(wildcard $(CITY_ASSETS)/sidemission.gmap)
	node tools/bake-roadblocks.cjs "$(CITY_ASSETS)" nitrofiles/city "$@"
$(HOSPITAL_PACK): nitrofiles/city/world.idx nitrofiles/city/near.bin tools/bake-hospital.cjs tools/road-collision.cjs tools/gmap.cjs tools/world-origin.cjs $(wildcard $(CITY_ASSETS)/mainMenu.gmap)
	node tools/bake-hospital.cjs "$(CITY_ASSETS)" nitrofiles/city "$@"
$(MISSION_INDEX): nitrofiles/mission-index/%: $(CITY_ASSETS)/%
	@mkdir -p "$(@D)"
	cp "$<" "$@"
$(MISSION_SCRIPTS) $(OPENING_TEXT) &: tools/index-mission-scripts.cjs $(CITY_ASSETS)/Missions.gmap $(CITY_ASSETS)/allscripts_pyarray.bin $(CITY_ASSETS)/Common_text.pycst
	@mkdir -p "$(@D)"
	node tools/index-mission-scripts.cjs "$(CITY_ASSETS)" "$(MISSION_SCRIPTS)" "$(OPENING_TEXT)"
$(OPENING_VOICES): tools/bake-opening-voice.cjs $(CITY_ASSETS)/Common_text.pycst $(OPENING_OGG)
	node tools/bake-opening-voice.cjs "$(CITY_ASSETS)" "$@" "$(FFMPEG)"
nitrofiles/roster/models.bin: tools/bake-roster.cjs tools/roster-bdae.cjs tools/character-rig.cjs tools/bdae-source.cjs tools/city-textures.cjs tools/simplify-mesh.cjs tools/gmap.cjs $(wildcard $(CITY_ASSETS)/car_*.bdae $(CITY_ASSETS)/bike_*.bdae $(CITY_ASSETS)/boat_*.bdae $(CITY_ASSETS)/heli_*.bdae $(CITY_ASSETS)/char_*.bdae $(CITY_ASSETS)/metro_*.bdae $(CITY_ASSETS)/gun_*.bdae $(CITY_ASSETS)/anim_ingame.bdae $(CITY_ASSETS)/anim_alligator.bdae $(CITY_ASSETS)/*.tga $(CITY_ASSETS)/collectibles.gmap)
	@mkdir -p nitrofiles/roster
	node tools/bake-roster.cjs "$(CITY_ASSETS)" "$@"
nitrofiles/roster/rail.bin: tools/bake-rail.cjs tools/gmap.cjs tools/world-origin.cjs $(wildcard $(CITY_ASSETS)/sidemission.gmap)
	@mkdir -p nitrofiles/roster
	node tools/bake-rail.cjs "$(CITY_ASSETS)" "$@"
nitrofiles/roster/spawns.bin: nitrofiles/roster/models.bin tools/bake-spawns.cjs tools/gmap.cjs tools/world-origin.cjs $(wildcard $(CITY_ASSETS)/collectibles.gmap $(CITY_ASSETS)/sidemission.gmap $(CITY_ASSETS)/metatypes.gmap)
	node tools/bake-spawns.cjs "$(CITY_ASSETS)" "$<" "$@"
clean:
	@rm -f $(TARGET).nds $(TARGET).elf $(BUILD)/*.o $(BUILD)/*.d $(BUILD)/*.lst
else
$(OUTPUT).nds: $(OUTPUT).elf $(NITRO_CITY) $(NITRO_HUD) $(NITRO_MEDKIT) $(NITRO_ROADS) $(NITRO_FILES)/models/char_main_character.bdae $(NITRO_FILES)/models/locomotion.bin $(NITRO_FILES)/models/taxi.bin $(NITRO_FILES)/models/civilians.bin $(NITRO_FILES)/models/speedboat.bin $(NITRO_FILES)/models/helicopter.bin $(NITRO_FILES)/models/motorcycle.bin $(NITRO_FILES)/models/police.bin $(NITRO_FILES)/textures/char_all.tga $(NITRO_FILES)/textures/props_alpha_02.tga
$(OUTPUT).elf: $(OFILES)
$(OUTPUT).nds: $(NITRO_ROSTER) $(NITRO_WEAPON_FX) $(NITRO_HOSPITAL) $(NITRO_ROADBLOCKS) $(NITRO_MISSION_INDEX)
-include $(OFILES:.o=.d)
endif
