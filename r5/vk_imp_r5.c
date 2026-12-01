/*
 * SPDX-FileCopyrightText: 2026 R5OS Contributors
 * SPDX-License-Identifier: MIT
 *
 * Vulkan platform implementation (Vkimp_*, KBD_*, RW_IN_*) for vkQuake2 on R5,
 * using VK_RFIVE_view_surface on a Haiku BWindow/BView.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../ref_vk/vk_local.h"
#include "../client/keys.h"
#include "../linux/rw_linux.h"
#include "vk_r5.h"
#include "r5_platform.h"

vkwstate_t vkw_state;

long
Q_ftol(float f)
{
	return (long)f;
}

/* Mouse & Keyboard state exported to vid_r5.c via dlsym */
static qboolean mouse_avail = false;
static qboolean mouse_active = false;
static qboolean mlooking = false;
static int mx = 0, my = 0;
static int old_mouse_x = 0, old_mouse_y = 0;

static in_state_t* in_state = NULL;
static Key_Event_fp_t Key_Event_fp = NULL;

static cvar_t* m_filter;
static cvar_t* in_mouse;
static cvar_t* sensitivity;
static cvar_t* lookstrafe;
static cvar_t* m_side;
static cvar_t* m_yaw;
static cvar_t* m_pitch;
static cvar_t* m_forward;
static cvar_t* freelook;

static void
on_r5_key(int q2_key, int down)
{
	if (Key_Event_fp)
		Key_Event_fp(q2_key, down ? true : false);
}

static void
on_r5_mouse_delta(int dx, int dy)
{
	mx += dx;
	my += dy;
}

static void
on_r5_quit(void)
{
	if (in_state && in_state->Quit_fp)
		in_state->Quit_fp();
}

static void
Force_CenterView_f(void)
{
	if (in_state)
		in_state->viewangles[PITCH] = 0;
}

static void
RW_IN_MLookDown(void)
{
	mlooking = true;
}

static void
RW_IN_MLookUp(void)
{
	mlooking = false;
	if (in_state && in_state->IN_CenterView_fp)
		in_state->IN_CenterView_fp();
}

void
RW_IN_Init(in_state_t* in_state_p)
{
	in_state = in_state_p;
	m_filter = ri.Cvar_Get("m_filter", "0", 0);
	in_mouse = ri.Cvar_Get("in_mouse", "1", CVAR_ARCHIVE);
	freelook = ri.Cvar_Get("freelook", "1", CVAR_ARCHIVE);
	lookstrafe = ri.Cvar_Get("lookstrafe", "0", 0);
	sensitivity = ri.Cvar_Get("sensitivity", "3", 0);
	m_pitch = ri.Cvar_Get("m_pitch", "0.022", 0);
	m_yaw = ri.Cvar_Get("m_yaw", "0.022", 0);
	m_forward = ri.Cvar_Get("m_forward", "1", 0);
	m_side = ri.Cvar_Get("m_side", "0.8", 0);

	ri.Cmd_AddCommand("+mlook", RW_IN_MLookDown);
	ri.Cmd_AddCommand("-mlook", RW_IN_MLookUp);
	ri.Cmd_AddCommand("force_centerview", Force_CenterView_f);

	mx = my = 0;
	mouse_avail = true;
}

void
RW_IN_Shutdown(void)
{
	if (mouse_avail) {
		ri.Cmd_RemoveCommand("+mlook");
		ri.Cmd_RemoveCommand("-mlook");
		ri.Cmd_RemoveCommand("force_centerview");
	}
	r5_win_set_mouse_capture(0);
	mouse_active = false;
	mouse_avail = false;
}

void
RW_IN_Commands(void)
{
}

void
RW_IN_Move(usercmd_t* cmd)
{
	if (!mouse_avail || !in_mouse->value)
		return;

	if (m_filter->value) {
		mx = (mx + old_mouse_x) / 2;
		my = (my + old_mouse_y) / 2;
	}
	old_mouse_x = mx;
	old_mouse_y = my;

	float fmx = (float)mx * sensitivity->value;
	float fmy = (float)my * sensitivity->value;

	if ((*in_state->in_strafe_state & 1) || (lookstrafe->value && mlooking))
		cmd->sidemove += (short)(m_side->value * fmx);
	else
		in_state->viewangles[YAW] -= m_yaw->value * fmx;

	if ((mlooking || freelook->value) && !(*in_state->in_strafe_state & 1))
		in_state->viewangles[PITCH] += m_pitch->value * fmy;
	else
		cmd->forwardmove -= (short)(m_forward->value * fmy);

	mx = my = 0;
}

void
RW_IN_Frame(void)
{
}

void
RW_IN_Activate(qboolean active)
{
	if (!mouse_avail || !in_mouse->value)
		active = false;
	if (active != mouse_active) {
		mouse_active = active;
		mx = my = 0;
		r5_win_set_mouse_capture(active ? 1 : 0);
	}
}

void
KBD_Init(Key_Event_fp_t fp)
{
	Key_Event_fp = fp;
}

void
KBD_Update(void)
{
	r5_win_pump_events();
}

void
KBD_Close(void)
{
	Key_Event_fp = NULL;
}

/* ======================================================================= */
/* Vkimp_*                                                                 */
/* ======================================================================= */

int
Vkimp_Init(void* hinstance, void* wndproc)
{
	(void)hinstance;
	(void)wndproc;
	return true;
}

void
Vkimp_Shutdown(void)
{
	r5_win_set_mouse_capture(0);
	r5_win_destroy();
}

int
Vkimp_SetMode(int* pwidth, int* pheight, int mode, qboolean fullscreen)
{
	int width = 0, height = 0;
	cvar_t* vid_xpos;
	cvar_t* vid_ypos;

	ri.Con_Printf(PRINT_ALL, "Initializing R5 Vulkan display\n");
	if (!ri.Vid_GetModeInfo(&width, &height, mode)) {
		ri.Con_Printf(PRINT_ALL, " invalid mode %d\n", mode);
		return rserr_invalid_mode;
	}
	ri.Con_Printf(PRINT_ALL, "...setting mode %d: %dx%d %s\n",
		mode, width, height, fullscreen ? "FS" : "W");

	Vkimp_Shutdown();

	vid_xpos = ri.Cvar_Get("vid_xpos", "60", CVAR_ARCHIVE);
	vid_ypos = ri.Cvar_Get("vid_ypos", "50", CVAR_ARCHIVE);
	if (!r5_win_create("vkQuake2 (Vulkan)", (int)vid_xpos->value,
			(int)vid_ypos->value, width, height, fullscreen ? 1 : 0,
			on_r5_key, on_r5_mouse_delta, on_r5_quit)) {
		return rserr_unknown;
	}

	if (fullscreen)
		r5_win_get_size(&width, &height);

	*pwidth = width;
	*pheight = height;
	ri.Vid_NewWindow(width, height);
	return rserr_ok;
}

void
Vkimp_GetInstanceExtensions(char** extensions, uint32_t* extCount)
{
	uint32_t instanceExtCount = 0;
	uint32_t numExts = 2;

	if (vkEnumerateInstanceExtensionProperties(NULL, &instanceExtCount, NULL) == VK_SUCCESS
		&& instanceExtCount > 0) {
		VkExtensionProperties* avail =
			(VkExtensionProperties*)malloc(sizeof(VkExtensionProperties) * instanceExtCount);
		if (avail != NULL) {
			if (vkEnumerateInstanceExtensionProperties(NULL, &instanceExtCount, avail) == VK_SUCCESS) {
				for (uint32_t i = 0; i < instanceExtCount; i++) {
					if (strcmp(VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME,
							avail[i].extensionName) == 0)
						vk_config.vk_khr_get_physical_device_properties2_available = true;
#if DEBUG_UTILS_AVAILABLE
					if (strcmp(VK_EXT_DEBUG_UTILS_EXTENSION_NAME,
							avail[i].extensionName) == 0)
						vk_config.vk_ext_debug_utils_supported = true;
#endif
#if DEBUG_REPORT_AVAILABLE
					if (strcmp(VK_EXT_DEBUG_REPORT_EXTENSION_NAME,
							avail[i].extensionName) == 0)
						vk_config.vk_ext_debug_report_supported = true;
#endif
				}
			}
			free(avail);
		}
	}

	if (extensions != NULL) {
		extensions[0] = (char*)VK_KHR_SURFACE_EXTENSION_NAME;
		extensions[1] = (char*)VK_RFIVE_VIEW_SURFACE_EXTENSION_NAME;
		if (vk_config.vk_khr_get_physical_device_properties2_available)
			extensions[numExts++] = (char*)VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME;
	}

	if (extCount != NULL)
		*extCount = vk_config.vk_khr_get_physical_device_properties2_available ? 3 : 2;
}

VkResult
Vkimp_CreateSurface(void)
{
	BView* view = (BView*)r5_win_get_view();
	if (view == NULL)
		return VK_ERROR_SURFACE_LOST_KHR;

	PFN_vkCreateViewSurfaceRFIVE createView =
		(PFN_vkCreateViewSurfaceRFIVE)vkGetInstanceProcAddr(vk_instance,
			"vkCreateViewSurfaceRFIVE");
	if (createView == NULL)
		return VK_ERROR_EXTENSION_NOT_PRESENT;

	VkViewSurfaceCreateInfoRFIVE info;
	memset(&info, 0, sizeof(info));
	info.sType = VK_STRUCTURE_TYPE_VIEW_SURFACE_CREATE_INFO_RFIVE;
	info.pNext = NULL;
	info.flags = 0;
	info.view = view;

	return createView(vk_instance, &info, NULL, &vk_surface);
}

void
Vkimp_BeginFrame(float camera_separation)
{
	(void)camera_separation;
}

void
Vkimp_EndFrame(void)
{
}

void
Vkimp_AppActivate(qboolean active)
{
	(void)active;
}
