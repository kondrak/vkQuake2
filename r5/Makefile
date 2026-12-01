# SPDX-FileCopyrightText: 2026 R5OS Contributors
# SPDX-License-Identifier: MIT
#
# Build vkQuake2 (vkQuake2, ref_vk.so, ref_soft.so, baseq2/gamex64.so) for
# R5 Operating System. Supports both native builds on R5 and cross-builds
# (override CC, CXX, EXTRA_CFLAGS, EXTRA_LDFLAGS, EXTRA_CLIENT_OBJS,
# EXTRA_CLIENT_LIBS, BUILD_DIR, OUT_DIR).

CC ?= gcc
CXX ?= g++
BUILD_DIR ?= build-r5
OUT_DIR ?= $(BUILD_DIR)/out

COMMON_CFLAGS = -O2 -DNDEBUG -fcommon -Dstricmp=strcasecmp -Dstrnicmp=strncasecmp \
	-D_DEFAULT_SOURCE -fno-strict-aliasing $(EXTRA_CFLAGS)
COMMON_CXXFLAGS = -std=c++17 $(COMMON_CFLAGS)

CLIENT_C_SRCS = \
	client/cl_cin.c client/cl_ents.c client/cl_fx.c client/cl_input.c \
	client/cl_inv.c client/cl_main.c client/cl_newfx.c client/cl_parse.c \
	client/cl_pred.c client/cl_tent.c client/cl_scrn.c client/cl_view.c \
	client/console.c client/keys.c client/menu.c \
	client/snd_dma.c client/snd_mem.c client/snd_mix.c \
	client/qmenu.c game/m_flash.c \
	qcommon/cmd.c qcommon/cmodel.c qcommon/common.c qcommon/crc.c \
	qcommon/cvar.c qcommon/files.c qcommon/md4.c qcommon/net_chan.c \
	server/sv_ccmds.c server/sv_ents.c server/sv_game.c server/sv_init.c \
	server/sv_main.c server/sv_send.c server/sv_user.c server/sv_world.c \
	null/cd_null.c \
	linux/vid_menu.c linux/glob.c linux/net_udp.c \
	game/q_shared.c qcommon/pmove.c \
	r5/sys_r5.c r5/vid_r5.c r5/snd_r5.c

CLIENT_CXX_SRCS = \
	r5/r5_app.cpp r5/r5_window.cpp r5/r5_sound.cpp

REF_VK_SRCS = \
	ref_vk/vk_buffer.c ref_vk/vk_cmd.c ref_vk/vk_common.c ref_vk/vk_device.c \
	ref_vk/vk_draw.c ref_vk/vk_image.c ref_vk/vk_light.c ref_vk/vk_mesh.c \
	ref_vk/vk_model.c ref_vk/vk_pipeline.c ref_vk/vk_rmain.c ref_vk/vk_rmisc.c \
	ref_vk/vk_rsurf.c ref_vk/vk_shaders.c ref_vk/vk_swapchain.c ref_vk/vk_validation.c \
	ref_vk/vk_warp.c \
	game/q_shared.c r5/vk_imp_r5.c

REF_SOFT_SRCS = \
	ref_soft/r_aclip.c ref_soft/r_alias.c ref_soft/r_bsp.c ref_soft/r_draw.c \
	ref_soft/r_edge.c ref_soft/r_image.c ref_soft/r_light.c ref_soft/r_main.c \
	ref_soft/r_misc.c ref_soft/r_model.c ref_soft/r_part.c ref_soft/r_poly.c \
	ref_soft/r_polyse.c ref_soft/r_rast.c ref_soft/r_scan.c ref_soft/r_sprite.c \
	ref_soft/r_surf.c \
	game/q_shared.c r5/sw_imp_r5.c

GAME_SRCS = \
	game/g_ai.c game/p_client.c game/g_cmds.c game/g_svcmds.c game/g_chase.c \
	game/g_combat.c game/g_func.c game/g_items.c game/g_main.c game/g_misc.c \
	game/g_monster.c game/g_phys.c game/g_save.c game/g_spawn.c game/g_target.c \
	game/g_trigger.c game/g_turret.c game/g_utils.c game/g_weapon.c \
	game/m_actor.c game/m_berserk.c game/m_boss2.c game/m_boss3.c \
	game/m_boss31.c game/m_boss32.c game/m_brain.c game/m_chick.c \
	game/m_flipper.c game/m_float.c game/m_flyer.c game/m_gladiator.c \
	game/m_gunner.c game/m_hover.c game/m_infantry.c game/m_insane.c \
	game/m_medic.c game/m_move.c game/m_mutant.c game/m_parasite.c \
	game/m_soldier.c game/m_supertank.c game/m_tank.c \
	game/p_hud.c game/p_trail.c game/p_view.c game/p_weapon.c \
	game/q_shared.c game/m_flash.c

CLIENT_OBJS = $(addprefix $(BUILD_DIR)/client/,$(CLIENT_C_SRCS:.c=.o)) \
              $(addprefix $(BUILD_DIR)/client/,$(CLIENT_CXX_SRCS:.cpp=.o))
REF_VK_OBJS = $(addprefix $(BUILD_DIR)/ref_vk/,$(REF_VK_SRCS:.c=.o)) $(BUILD_DIR)/ref_vk/ref_vk/vk_mem_alloc.o
REF_SOFT_OBJS = $(addprefix $(BUILD_DIR)/ref_soft/,$(REF_SOFT_SRCS:.c=.o))
GAME_OBJS = $(addprefix $(BUILD_DIR)/game/,$(GAME_SRCS:.c=.o))

.PHONY: all clean

all: $(OUT_DIR)/vkQuake2 $(OUT_DIR)/ref_vk.so $(OUT_DIR)/ref_soft.so $(OUT_DIR)/baseq2/gamex64.so

$(BUILD_DIR)/client/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(COMMON_CFLAGS) -c -o $@ $<

$(BUILD_DIR)/client/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(COMMON_CXXFLAGS) -c -o $@ $<

$(BUILD_DIR)/ref_vk/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(COMMON_CFLAGS) -fPIC -c -o $@ $<

$(BUILD_DIR)/ref_vk/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(COMMON_CXXFLAGS) -fPIC -c -o $@ $<

$(BUILD_DIR)/ref_soft/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(COMMON_CFLAGS) -fPIC -c -o $@ $<

$(BUILD_DIR)/game/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(COMMON_CFLAGS) -fPIC -c -o $@ $<

$(OUT_DIR)/vkQuake2: $(CLIENT_OBJS) $(EXTRA_CLIENT_OBJS)
	@mkdir -p $(dir $@)
	$(CXX) -o $@ $(CLIENT_OBJS) $(EXTRA_CLIENT_OBJS) $(EXTRA_LDFLAGS) -Wl,--export-dynamic \
		$(EXTRA_CLIENT_LIBS) -lbe -lmedia -lgame -lnetwork -lroot

$(OUT_DIR)/ref_vk.so: $(REF_VK_OBJS)
	@mkdir -p $(dir $@)
	$(CXX) -shared -o $@ $(REF_VK_OBJS) $(EXTRA_LDFLAGS) -lvulkan -lroot

$(OUT_DIR)/ref_soft.so: $(REF_SOFT_OBJS)
	@mkdir -p $(dir $@)
	$(CC) -shared -o $@ $(REF_SOFT_OBJS) $(EXTRA_LDFLAGS) -lroot

$(OUT_DIR)/baseq2/gamex64.so: $(GAME_OBJS)
	@mkdir -p $(dir $@)
	$(CC) -shared -o $@ $(GAME_OBJS) $(EXTRA_LDFLAGS) -lroot

clean:
	rm -rf $(BUILD_DIR)
