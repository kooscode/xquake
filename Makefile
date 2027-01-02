# ioquake3 for the original Xbox, built with XODK (the Xbox Open Development Kit) as it ships: plain GNU make, the SDK's
# xodk.mk, no CMake. The client and the server are one title; the renderer (renderergl1, on XODK's OpenGL 1.5) is
# linked in; OpenArena's game, cgame and ui are compiled in as native code.
#
#     make                  build/xbox/default.xbe
#     make assets           the game data (OA_DATA) made ready for the console in build/assets/ (misc/xodk/make_assets.py)
#     make disc             the XBE and that data in build/xbox/
#     make iso              build/xquake/: the disc image, data included, beside the SDK's ISO launcher
#     make bench            build/bench.iso: the disc with misc/xodk/benchmark.cfg as its autoexec.cfg
#     make run              the disc folder sent to the console (or XODK_TARGET=xemu) and started
#     make XODK_SDK=...     another unzipped SDK instead of the pinned release
#     make XODK_ZIP=...     the pinned release from a zip you already have, instead of downloading it
#
# The game data is not part of the port: OpenArena's baseoa folder (GPL-2, openarena.ws) goes on the disc beside the
# XBE. Settings and saves go to the dashboard's saves folder on E: (E:\UDATA\<title ID>\).

# The XODK release xquake is built with. The first build downloads it into third_party/xodk_sdk (not in git) and checks
# its SHA-256; XODK_SDK, here, in a local.mk beside this Makefile (not in git) or on the command line, uses another.
XODK_VERSION := 0.1.16
XODK_SDK_ZIP := xodk_v$(XODK_VERSION)_linux_x86_64
XODK_SDK_URL := https://github.com/kooscode/xodk/releases/download/v$(XODK_VERSION)/$(XODK_SDK_ZIP).zip
XODK_SDK_SHA256 := a3e6fbae7595238e0f1eab9b89d2996d004ab9df105eb8842a24ae63ee0da171
XODK_SDK_DIR := $(CURDIR)/third_party/xodk_sdk
XODK_SDK_PINNED := $(XODK_SDK_DIR)/$(XODK_SDK_ZIP)/xodk

# Where the game data is, too: OpenArena 0.8.8's baseoa folder
-include local.mk
XODK_SDK ?= $(XODK_SDK_PINNED)
OA_DATA ?= $(CURDIR)/third_party/openarena/baseoa
BASEGAME ?= baseoa

XODK_TITLE := xquake
XODK_TITLE_ID := 58510001
# Sent to Xbox Live with the title's ID: consoles find each other's games when both are the same
XODK_TITLE_VERSION := 1
# The icon dashboards show for the title: the menus' logo on black
XODK_TITLE_IMAGE := misc/xodk/art/xquake-icon.png

CODE := code

COMMON_SOURCES := \
    qcommon/cm_load.c qcommon/cm_patch.c qcommon/cm_polylib.c qcommon/cm_test.c qcommon/cm_trace.c qcommon/cmd.c \
    qcommon/common.c qcommon/cvar.c qcommon/files.c qcommon/md4.c qcommon/md5.c qcommon/msg.c qcommon/net_chan.c \
    qcommon/net_ip.c qcommon/huffman.c qcommon/q_math.c qcommon/q_shared.c qcommon/unzip.c qcommon/ioapi.c qcommon/vm.c \
    qcommon/vm_interpreted.c

SYSTEM_SOURCES := sys/con_log.c sys/con_xodk.c sys/sys_main.c sys/sys_xodk.c

SERVER_SOURCES := \
    server/sv_bot.c server/sv_client.c server/sv_ccmds.c server/sv_game.c server/sv_init.c server/sv_main.c \
    server/sv_net_chan.c server/sv_snapshot.c server/sv_world.c

BOTLIB_SOURCES := $(addprefix botlib/, \
    be_aas_bspq3.c be_aas_cluster.c be_aas_debug.c be_aas_entity.c be_aas_file.c be_aas_main.c be_aas_move.c \
    be_aas_optimize.c be_aas_reach.c be_aas_route.c be_aas_routealt.c be_aas_sample.c be_ai_char.c be_ai_chat.c \
    be_ai_gen.c be_ai_goal.c be_ai_move.c be_ai_weap.c be_ai_weight.c be_ea.c be_interface.c l_crc.c l_libvar.c \
    l_log.c l_memory.c l_precomp.c l_script.c l_struct.c)

CLIENT_SOURCES := \
    client/cl_cgame.c client/cl_cin.c client/cl_console.c client/cl_input.c client/cl_keys.c client/cl_main.c \
    client/cl_net_chan.c client/cl_pad.c client/cl_parse.c client/cl_scrn.c client/cl_ui.c client/cl_avi.c client/snd_adpcm.c \
    client/snd_dma.c client/snd_mem.c client/snd_mix.c client/snd_apu.c client/snd_wavelet.c client/snd_main.c client/snd_codec.c \
    client/snd_codec_wav.c client/snd_codec_ogg.c client/snd_openal.c sdl/sdl_input.c sdl/sdl_snd.c

RENDERER_SOURCES := \
    renderercommon/tr_font.c renderercommon/tr_image_bmp.c renderercommon/tr_image_jpg.c \
    renderercommon/tr_image_pcx.c renderercommon/tr_image_png.c renderercommon/tr_image_pvr.c \
    renderercommon/tr_image_tga.c renderercommon/tr_noise.c renderercommon/puff.c \
    $(addprefix renderergl1/, \
        tr_animation.c tr_backend.c tr_bsp.c tr_cmds.c tr_curve.c tr_flares.c tr_image.c tr_init.c tr_light.c \
        tr_main.c tr_marks.c tr_mesh.c tr_model.c tr_model_iqm.c tr_scene.c tr_shade.c tr_shade_calc.c tr_shader.c \
        tr_shadows.c tr_sky.c tr_surface.c tr_world.c tr_nv2a.c) \
    sdl/sdl_gamma.c sdl/sdl_glimp.c

GAME_SOURCES := $(COMMON_SOURCES) $(SYSTEM_SOURCES) $(SERVER_SOURCES) $(BOTLIB_SOURCES) $(CLIENT_SOURCES) \
    $(RENDERER_SOURCES)
# The console's menus: XODK's widgets (C++), in place of OpenArena's q3_ui (code/xui; the client loads it as its ui)
XUI_SOURCES := xui/xui_engine.c xui/xui_game.c xui/xui_main.cpp xui/xui_look.cpp xui/xui_effects.cpp xui/xui_gamedata.cpp \
    xui/xui_campaign.cpp xui/xui_play.cpp xui/xui_options.cpp xui/xui_live.cpp xui/xui_livescreens.cpp \
    xui/xui_messages.cpp xui/xui_friendscreens.cpp
XODK_SOURCES := $(addprefix $(CODE)/, $(GAME_SOURCES) $(XUI_SOURCES))

# BOTLIB: the bots are in the server. C_ONLY: no x86 assembly (Q_ftol is lrintf). USE_CODEC_VORBIS: Ogg Vorbis music
# and sounds, decoded by the SDK's SDL_mixer. NDEBUG: a release build (no zone debugging). zlib, for the pk3 files, is
# the SDK's. -fno-math-errno: rounding a float is then one instruction, not a call.
XODK_CFLAGS_EXTRA := -DNDEBUG -fno-math-errno -DBOTLIB -DC_ONLY -DUSE_CODEC_VORBIS -DXODK_BASEGAME=\"$(BASEGAME)\" -fno-strict-aliasing -Wno-format-zero-length -Wno-format-nonliteral -Wno-deprecated-non-prototype

# --- OpenArena's game modules, compiled in (no QVM interpreter)
#
# The game (qagame) and cgame of OpenArena 0.8.8 (code/openarena, GPL-2, from github.com/OpenArena/gamecode branch
# oa-0.8.8) are built as native code (its q3_ui is not: the console has menus of its own, code/xui). Each module is
# compiled on its own with its define (QAGAME, CGAME),
# then every symbol it defines is renamed with the module's prefix (qagame_vmMain, cgame_Q_strncpyz, ...), so the three
# copies of the shared code (bg_*, q_shared, q_math) live side by side in one XBE. The engine finds them by name
# (sys_xodk.c, Sys_LoadStaticModule).

OA_CODE := code/openarena/code
OA_GAME_SOURCES := $(addprefix game/, g_main.c ai_chat.c ai_cmd.c ai_dmnet.c ai_dmq3.c ai_main.c ai_team.c ai_vcmd.c \
    bg_misc.c bg_lib.c bg_pmove.c bg_slidemove.c g_active.c g_arenas.c g_admin.c g_bot.c g_client.c g_cmds.c \
    g_cmds_ext.c g_combat.c g_items.c bg_alloc.c g_fileops.c g_killspree.c g_misc.c g_missile.c g_mover.c \
    g_playerstore.c g_session.c g_spawn.c g_svcmds.c g_svcmds_ext.c g_target.c g_team.c g_trigger.c g_unlagged.c \
    g_utils.c g_vote.c g_weapon.c g_syscalls.c) qcommon/q_math.c qcommon/q_shared.c
OA_CGAME_SOURCES := cgame/cg_main.c game/bg_misc.c game/bg_lib.c game/bg_pmove.c game/bg_slidemove.c \
    $(addprefix cgame/, cg_challenges.c cg_consolecmds.c cg_draw.c cg_drawtools.c cg_effects.c cg_ents.c cg_event.c \
    cg_info.c cg_localents.c cg_marks.c cg_players.c cg_playerstate.c cg_predict.c cg_scoreboard.c cg_servercmds.c \
    cg_snapshot.c cg_unlagged.c cg_view.c cg_weapons.c cg_syscalls.c) qcommon/q_math.c qcommon/q_shared.c

OA_MODULE_DEFINE_qagame := QAGAME
OA_MODULE_DEFINE_cgame := CGAME
# Each module's data and bss go to sections of their own (#pragma data_seg and bss_seg, grouped as .xxdat$m between the
# engine's markers in .xxdat$a and .xxdat$z), so the engine can put them back as they were at start-up whenever the
# module is loaded again: a QVM's memory is fresh on every load, and the modules rely on it.
OA_MODULE_DATA_qagame := .qgdat
OA_MODULE_BSS_qagame := .qgbss
OA_MODULE_DATA_cgame := .cgdat
OA_MODULE_BSS_cgame := .cgbss
OA_MODULE_CFLAGS := -DNDEBUG -fno-strict-aliasing -fno-math-errno -w -Wno-format-zero-length -Wno-format-nonliteral \
    -Wno-deprecated-non-prototype -Wno-implicit-function-declaration

# oa_module(NAME, SOURCES): the module's objects, their renamed copies and its archive build/modules/libNAME.a
define oa_module
OA_$(1)_OBJECTS := $$(patsubst %.c,$$(BUILD)/modules/$(1)/%.o,$(2))
$$(BUILD)/modules/$(1)_sections.h: $$(CURDIR)/Makefile
	@mkdir -p $$(@D)
	$$(QUIET)printf '#pragma data_seg("%s$$$$m")\n#pragma bss_seg("%s$$$$m")\n' \
	    $$(OA_MODULE_DATA_$(1)) $$(OA_MODULE_BSS_$(1)) > $$@
$$(BUILD)/modules/$(1)/%.o: $$(CURDIR)/$$(OA_CODE)/%.c $$(BUILD)/modules/$(1)_sections.h $$(CURDIR)/Makefile
	@mkdir -p $$(@D)
	@echo "[ CC   ] $(1): $$*.c"
	$$(QUIET)$$(CC) $$(XODK_CFLAGS) -D$$(OA_MODULE_DEFINE_$(1)) $$(OA_MODULE_CFLAGS) -fms-extensions \
	    -include $$(BUILD)/modules/$(1)_sections.h -MD -MP -c -o $$@ $$<
$$(BUILD)/modules/$(1).symbols: $$(OA_$(1)_OBJECTS)
	$$(QUIET)$$(NM) --defined-only --extern-only --format=just-symbols $$^ | grep '^_' | sort -u | \
	    sed 's/^_\(.*\)$$$$/_\1 _$(1)_\1/' > $$@
$$(BUILD)/modules/lib$(1).a: $$(BUILD)/modules/$(1).symbols
	@echo "[ AR   ] lib$(1).a"
	$$(QUIET)rm -rf $$(BUILD)/modules/$(1)-renamed && mkdir -p $$(BUILD)/modules/$(1)-renamed
	$$(QUIET)i=0; for o in $$(OA_$(1)_OBJECTS); do i=$$$$((i+1)); \
	    $$(OBJCOPY) --redefine-syms=$$< $$$$o $$(BUILD)/modules/$(1)-renamed/$$$$i.o || exit 1; done
	$$(QUIET)rm -f $$@ && $$(ARCHIVER) rcs $$@ $$(BUILD)/modules/$(1)-renamed/*.o
endef

NM = $(XODK_LLVM)/bin/llvm-nm
XODK_LIBRARIES_EXTRA = $(BUILD)/modules/libqagame.a $(BUILD)/modules/libcgame.a

ifeq ($(wildcard $(XODK_SDK)/xodk.mk),)
ifeq ($(XODK_SDK),$(XODK_SDK_PINNED))
ifneq ($(shell sh $(CURDIR)/misc/xodk/fetch_xodk.sh $(XODK_SDK_URL) $(XODK_SDK_SHA256) $(XODK_SDK_DIR) $(XODK_ZIP) && echo ok),ok)
$(error XODK $(XODK_VERSION) could not be fetched)
endif
else
$(error XODK is missing: XODK_SDK ($(XODK_SDK)) has no xodk.mk)
endif
endif
include $(XODK_SDK)/xodk.mk

$(eval $(call oa_module,qagame,$(OA_GAME_SOURCES)))
$(eval $(call oa_module,cgame,$(OA_CGAME_SOURCES)))
-include $(shell find $(BUILD)/modules -name '*.d' 2>/dev/null)


# A change of flags here rebuilds everything.
$(TITLE_OBJECTS): $(CURDIR)/Makefile

# --- The disc: the XBE and the game data

.PHONY: disc
disc: $(XBOX_DIR)/default.xbe $(XBOX_DIR)/$(BASEGAME)

# The data made ready for the console (misc/xodk/make_assets.py): every picture as a DDS file of DXT blocks with its
# mipmap levels and, for the world's textures, a normal map; every sound as Xbox ADPCM; DDS and
# Ogg files stored rather than deflated in the archives. The console then decodes and compresses no picture at load.
# OA_ASSETS := no puts the data on the disc as it is instead.
OA_ASSETS ?= yes
ASSETS := $(OUTPUT)/assets/$(BASEGAME)
ADPCM_ENCODER := $(dir $(TEXTURE_COMPRESSOR))adpcm_encoder$(XODK_EXE)

.PHONY: assets
assets: $(ASSETS)/.done

$(ASSETS)/.done: $(wildcard $(OA_DATA)/*.pk3) $(CURDIR)/misc/xodk/make_assets.py $(TEXTURE_COMPRESSOR) $(ADPCM_ENCODER)
	@test -d $(OA_DATA) || { echo "OA_DATA ($(OA_DATA)) is not a folder with the game's pk3 files" >&2; exit 1; }
	@echo "[ ASSET ] $(BASEGAME) from $(OA_DATA)"
	$(QUIET)rm -rf $(ASSETS) && mkdir -p $(ASSETS)
	$(QUIET)python3 -I $(CURDIR)/misc/xodk/make_assets.py --compressor $(TEXTURE_COMPRESSOR) --adpcm $(ADPCM_ENCODER) $(OA_DATA) $(ASSETS)
	@touch $@

# The data is linked rather than copied where the file system allows it (it is a few hundred MB).
ifeq ($(OA_ASSETS),yes)
$(XBOX_DIR)/$(BASEGAME): $(ASSETS)/.done
	@echo "[ DATA ] $(BASEGAME) from $(ASSETS)"
	$(QUIET)rm -rf $@ && mkdir -p $@ && { cp -l $(ASSETS)/*.pk3 $@/ 2>/dev/null || cp $(ASSETS)/*.pk3 $@/; }
else
$(XBOX_DIR)/$(BASEGAME): $(wildcard $(OA_DATA)/*.pk3)
	@test -d $(OA_DATA) || { echo "OA_DATA ($(OA_DATA)) is not a folder with the game's pk3 files" >&2; exit 1; }
	@echo "[ DATA ] $(BASEGAME) from $(OA_DATA)"
	$(QUIET)rm -rf $@ && mkdir -p $@ && { cp -l $(OA_DATA)/*.pk3 $@/ 2>/dev/null || cp $(OA_DATA)/*.pk3 $@/; }
endif

$(ISO): $(XBOX_DIR)/$(BASEGAME)

# --- The benchmark disc: the game with misc/xodk/benchmark.cfg as its autoexec.cfg

BENCH := $(OUTPUT)/bench

.PHONY: bench
bench: $(BENCH).iso

$(BENCH).iso: $(XBOX_DIR)/default.xbe $(XBOX_DIR)/$(BASEGAME) $(CURDIR)/misc/xodk/benchmark.cfg $(EXTRACT_XISO)
	@echo "[ ISO  ] bench.iso"
	$(QUIET)rm -rf $(BENCH) && mkdir -p $(BENCH)/$(BASEGAME)
	$(QUIET)cp -l $(XBOX_DIR)/default.xbe $(BENCH)/ 2>/dev/null || cp $(XBOX_DIR)/default.xbe $(BENCH)/
	$(QUIET)cp -l $(XBOX_DIR)/$(BASEGAME)/*.pk3 $(BENCH)/$(BASEGAME)/ 2>/dev/null || cp $(XBOX_DIR)/$(BASEGAME)/*.pk3 $(BENCH)/$(BASEGAME)/
	$(QUIET)cp $(CURDIR)/misc/xodk/benchmark.cfg $(BENCH)/$(BASEGAME)/autoexec.cfg
	$(QUIET)$(EXTRACT_XISO) -c $(BENCH) $@ >/dev/null
