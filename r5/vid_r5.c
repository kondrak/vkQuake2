/*
 * SPDX-FileCopyrightText: 2026 R5OS Contributors
 * SPDX-License-Identifier: MIT
 *
 * Video frontend for vkQuake2 on R5 Operating System.
 * Vulkan (ref_vk.so) is the default renderer; if Vulkan cannot start,
 * falls back cleanly to the software renderer (ref_soft.so).
 */
#include <assert.h>
#include <ctype.h>
#include <dlfcn.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "../client/client.h"
#include "../linux/rw_linux.h"
#include "r5_platform.h"

refexport_t re;

cvar_t* vid_gamma;
cvar_t* vid_ref;
cvar_t* vid_xpos;
cvar_t* vid_ypos;
cvar_t* vid_fullscreen;
cvar_t* vid_refresh;
cvar_t* vid_hudscale;
cvar_t* r_customwidth;
cvar_t* r_customheight;
cvar_t* viewsize;

viddef_t viddef;
void* reflib_library = NULL;
qboolean reflib_active = false;

void Do_Key_Event(int key, qboolean down);

void (*KBD_Update_fp)(void);
void (*KBD_Init_fp)(Key_Event_fp_t fp);
void (*KBD_Close_fp)(void);

in_state_t in_state;

void (*RW_IN_Init_fp)(in_state_t* in_state_p);
void (*RW_IN_Shutdown_fp)(void);
void (*RW_IN_Activate_fp)(qboolean active);
void (*RW_IN_Commands_fp)(void);
void (*RW_IN_Move_fp)(usercmd_t* cmd);
void (*RW_IN_Frame_fp)(void);

void Real_IN_Init(void);

#define MAXPRINTMSG 8192

void
VID_Printf(int print_level, char* fmt, ...)
{
	va_list argptr;
	char msg[MAXPRINTMSG];

	va_start(argptr, fmt);
	vsnprintf(msg, sizeof(msg), fmt, argptr);
	va_end(argptr);

	if (print_level == PRINT_ALL)
		Com_Printf("%s", msg);
	else
		Com_DPrintf("%s", msg);
}

void
VID_Error(int err_level, char* fmt, ...)
{
	va_list argptr;
	char msg[MAXPRINTMSG];

	va_start(argptr, fmt);
	vsnprintf(msg, sizeof(msg), fmt, argptr);
	va_end(argptr);

	Com_Error(err_level, "%s", msg);
}

void
VID_Restart_f(void)
{
	vid_ref->modified = true;
}

typedef struct vidmode_s {
	const char* description;
	int width, height;
	int mode;
} vidmode_t;

static vidmode_t vid_modes[] = {
	{ "Mode 0: 320x240",   320, 240,   0 },
	{ "Mode 1: 400x300",   400, 300,   1 },
	{ "Mode 2: 512x384",   512, 384,   2 },
	{ "Mode 3: 640x480",   640, 480,   3 },
	{ "Mode 4: 800x600",   800, 600,   4 },
	{ "Mode 5: 960x720",   960, 720,   5 },
	{ "Mode 6: 1024x768",  1024, 768,  6 },
	{ "Mode 7: 1152x864",  1152, 864,  7 },
	{ "Mode 8: 1280x960",  1280, 960,  8 },
	{ "Mode 9: 1366x768",  1366, 768,  9 },
	{ "Mode 10: 1600x1200", 1600, 1200, 10 },
	{ "Mode 11: 1920x1080", 1920, 1080, 11 },
	{ "Mode 12: 1920x1200", 1920, 1200, 12 },
	{ "Mode 13: 2048x1536", 2048, 1536, 13 },
	{ "Mode 14: 2560x1440", 2560, 1440, 14 },
	{ "Mode 15: 3840x2160", 3840, 2160, 15 },
};

#define VID_NUM_MODES ((int)(sizeof(vid_modes) / sizeof(vid_modes[0])))

qboolean
VID_GetModeInfo(int* width, int* height, int mode)
{
	if (mode == -1) {
		*width = (int)r_customwidth->value;
		*height = (int)r_customheight->value;
		return true;
	}
	if (mode < 0 || mode >= VID_NUM_MODES)
		return false;

	*width = vid_modes[mode].width;
	*height = vid_modes[mode].height;
	return true;
}

void
VID_NewWindow(int width, int height)
{
	char hudscale[8];
	int wscale, hscale;

	viddef.width = (unsigned)width;
	viddef.height = (unsigned)height;

	wscale = (int)viddef.width / 800;
	hscale = (int)viddef.height / 480;
	if (wscale > hscale)
		wscale = hscale;
	if (wscale < 1)
		wscale = 1;

	snprintf(hudscale, sizeof(hudscale), "%2d", wscale);
	vid_hudscale = Cvar_Set("hudscale", hudscale);
}

void
VID_FreeReflib(void)
{
	if (reflib_library != NULL) {
		if (KBD_Close_fp)
			KBD_Close_fp();
		if (RW_IN_Shutdown_fp)
			RW_IN_Shutdown_fp();
		dlclose(reflib_library);
	}

	KBD_Init_fp = NULL;
	KBD_Update_fp = NULL;
	KBD_Close_fp = NULL;
	RW_IN_Init_fp = NULL;
	RW_IN_Shutdown_fp = NULL;
	RW_IN_Activate_fp = NULL;
	RW_IN_Commands_fp = NULL;
	RW_IN_Move_fp = NULL;
	RW_IN_Frame_fp = NULL;

	memset(&re, 0, sizeof(re));
	reflib_library = NULL;
	reflib_active = false;
}

qboolean
VID_LoadRefresh(char* name)
{
	refimport_t ri;
	GetRefAPI_t GetRefAPI;
	char exe_dir[MAX_OSPATH];
	char so_path[MAX_OSPATH];

	if (reflib_active) {
		if (KBD_Close_fp)
			KBD_Close_fp();
		if (RW_IN_Shutdown_fp)
			RW_IN_Shutdown_fp();
		KBD_Close_fp = NULL;
		RW_IN_Shutdown_fp = NULL;
		re.Shutdown();
		VID_FreeReflib();
	}

	Com_Printf("------- Loading %s -------\n", name);

	if (!r5_get_exe_dir(exe_dir, sizeof(exe_dir))) {
		Com_Printf("LoadLibrary(\"%s\") failed: could not locate exe dir\n", name);
		return false;
	}
	snprintf(so_path, sizeof(so_path), "%s/%s", exe_dir, name);

	reflib_library = dlopen(so_path, RTLD_LAZY | RTLD_GLOBAL);
	if (reflib_library == NULL) {
		Com_Printf("LoadLibrary(\"%s\") failed: %s\n", so_path, dlerror());
		return false;
	}
	Com_Printf("LoadLibrary(\"%s\")\n", so_path);

	ri.Cmd_AddCommand = Cmd_AddCommand;
	ri.Cmd_RemoveCommand = Cmd_RemoveCommand;
	ri.Cmd_Argc = Cmd_Argc;
	ri.Cmd_Argv = Cmd_Argv;
	ri.Cmd_ExecuteText = Cbuf_ExecuteText;
	ri.Con_Printf = VID_Printf;
	ri.Sys_Error = VID_Error;
	ri.FS_LoadFile = FS_LoadFile;
	ri.FS_FreeFile = FS_FreeFile;
	ri.FS_Gamedir = FS_Gamedir;
	ri.Cvar_Get = Cvar_Get;
	ri.Cvar_Set = Cvar_Set;
	ri.Cvar_SetValue = Cvar_SetValue;
	ri.Vid_GetModeInfo = VID_GetModeInfo;
	ri.Vid_MenuInit = VID_MenuInit;
	ri.Vid_NewWindow = VID_NewWindow;

	GetRefAPI = (GetRefAPI_t)dlsym(reflib_library, "GetRefAPI");
	if (GetRefAPI == NULL) {
		VID_FreeReflib();
		Com_Error(ERR_FATAL, "dlsym GetRefAPI failed on %s", name);
	}

	re = GetRefAPI(ri);
	if (re.api_version != API_VERSION) {
		VID_FreeReflib();
		Com_Error(ERR_FATAL, "%s has incompatible api_version", name);
	}

	in_state.IN_CenterView_fp = IN_CenterView;
	in_state.Key_Event_fp = Do_Key_Event;
	in_state.Quit_fp = CL_Quit_f;
	in_state.viewangles = cl.viewangles;
	in_state.in_strafe_state = &in_strafe.state;

	if ((RW_IN_Init_fp = dlsym(reflib_library, "RW_IN_Init")) == NULL
		|| (RW_IN_Shutdown_fp = dlsym(reflib_library, "RW_IN_Shutdown")) == NULL
		|| (RW_IN_Activate_fp = dlsym(reflib_library, "RW_IN_Activate")) == NULL
		|| (RW_IN_Commands_fp = dlsym(reflib_library, "RW_IN_Commands")) == NULL
		|| (RW_IN_Move_fp = dlsym(reflib_library, "RW_IN_Move")) == NULL
		|| (RW_IN_Frame_fp = dlsym(reflib_library, "RW_IN_Frame")) == NULL) {
		VID_FreeReflib();
		Com_Printf("No RW_IN functions in %s\n", name);
		return false;
	}

	Real_IN_Init();

	if (!re.Init(0, 0)) {
		re.Shutdown();
		VID_FreeReflib();
		return false;
	}

	if ((KBD_Init_fp = dlsym(reflib_library, "KBD_Init")) == NULL
		|| (KBD_Update_fp = dlsym(reflib_library, "KBD_Update")) == NULL
		|| (KBD_Close_fp = dlsym(reflib_library, "KBD_Close")) == NULL) {
		re.Shutdown();
		VID_FreeReflib();
		Com_Printf("No KBD functions in %s\n", name);
		return false;
	}

	KBD_Init_fp(Do_Key_Event);
	Key_ClearStates();

	Com_Printf("------------------------------------\n");
	reflib_active = true;
	return true;
}

void
VID_CheckChanges(void)
{
	char name[100];

	if (vid_ref->modified)
		S_StopAllSounds();

	while (vid_ref->modified) {
		vid_ref->modified = false;
		vid_fullscreen->modified = true;
		cl.refresh_prepped = false;
		cls.disable_screen = true;

		/* Normalize unknown renderer names to "vk" (default) or "soft". */
		if (strcmp(vid_ref->string, "vk") != 0
			&& strcmp(vid_ref->string, "soft") != 0) {
			Cvar_Set("vid_ref", "vk");
			vid_ref->modified = false;
		}

		snprintf(name, sizeof(name), "ref_%s.so", vid_ref->string);
		if (!VID_LoadRefresh(name)) {
			if (strcmp(vid_ref->string, "soft") == 0) {
				cvar_t* sw_mode = Cvar_Get("sw_mode", "3", 0);
				if (sw_mode->value != 0) {
					Cvar_SetValue("sw_mode", 0);
					if (!VID_LoadRefresh(name))
						Com_Error(ERR_FATAL, "Couldn't fall back to software refresh!");
				} else {
					Com_Error(ERR_FATAL, "Couldn't fall back to software refresh!");
				}
			} else {
				Com_Printf("Vulkan renderer failed; falling back to software renderer (ref_soft.so).\n");
				Cvar_Set("vid_ref", "soft");
			}
		}
		cls.disable_screen = false;
	}

	if (vid_refresh->modified) {
		vid_refresh->modified = false;
		cl.refresh_prepped = false;
	}
}

void
VID_Init(void)
{
	vid_ref = Cvar_Get("vid_ref", "vk", CVAR_ARCHIVE);
	vid_xpos = Cvar_Get("vid_xpos", "60", CVAR_ARCHIVE);
	vid_ypos = Cvar_Get("vid_ypos", "50", CVAR_ARCHIVE);
	vid_fullscreen = Cvar_Get("vid_fullscreen", "0", CVAR_ARCHIVE);
	vid_refresh = Cvar_Get("vid_refresh", "0", CVAR_NOSET);
	vid_gamma = Cvar_Get("vid_gamma", "1", CVAR_ARCHIVE);
	r_customwidth = Cvar_Get("r_customwidth", "800", CVAR_ARCHIVE);
	r_customheight = Cvar_Get("r_customheight", "600", CVAR_ARCHIVE);
	viewsize = Cvar_Get("viewsize", "100", CVAR_ARCHIVE);

	Cmd_AddCommand("vid_restart", VID_Restart_f);
	VID_CheckChanges();
}

void
VID_Shutdown(void)
{
	if (reflib_active) {
		if (KBD_Close_fp)
			KBD_Close_fp();
		if (RW_IN_Shutdown_fp)
			RW_IN_Shutdown_fp();
		KBD_Close_fp = NULL;
		RW_IN_Shutdown_fp = NULL;
		re.Shutdown();
		VID_FreeReflib();
	}
}

/* ======================================================================= */
/* Input forwarding                                                        */
/* ======================================================================= */

cvar_t* in_joystick;

void
IN_Init(void)
{
	in_joystick = Cvar_Get("in_joystick", "0", CVAR_ARCHIVE);
}

void
Real_IN_Init(void)
{
	if (RW_IN_Init_fp)
		RW_IN_Init_fp(&in_state);
}

void
IN_Shutdown(void)
{
	if (RW_IN_Shutdown_fp)
		RW_IN_Shutdown_fp();
}

void
IN_Commands(void)
{
	if (RW_IN_Commands_fp)
		RW_IN_Commands_fp();
}

void
IN_Move(usercmd_t* cmd)
{
	if (RW_IN_Move_fp)
		RW_IN_Move_fp(cmd);
}

void
IN_Frame(void)
{
	if (RW_IN_Activate_fp) {
		if (!cl.refresh_prepped || cls.key_dest == key_console || cls.key_dest == key_menu)
			RW_IN_Activate_fp(false);
		else
			RW_IN_Activate_fp(true);
	}
	if (RW_IN_Frame_fp)
		RW_IN_Frame_fp();
}

void
IN_Activate(qboolean active)
{
	(void)active;
}

void
Do_Key_Event(int key, qboolean down)
{
	if (key < 256)
		Key_Event(key, down, (unsigned)Sys_Milliseconds());
}
