/*
 * SPDX-FileCopyrightText: 2026 R5OS Contributors
 * SPDX-License-Identifier: MIT
 *
 * Pure C interface between vkQuake2 C code and the R5 / Haiku C++ platform layer.
 */
#ifndef R5_PLATFORM_H
#define R5_PLATFORM_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Engine entry point invoked on the worker thread after BApplication and
 * first-start game-data setup complete. */
typedef int (*r5_engine_main_fn)(int argc, char** argv,
	const char* basedir, const char* cddir);

/* Starts BApplication, ensures game data is available (showing the First-Start
 * window on a fresh start), launches engine_main on a worker thread, and runs
 * BApplication::Run() on the main thread. */
int r5_run_app(int argc, char** argv, r5_engine_main_fn engine_main);

/* Requests BApplication to quit (called when engine exits). */
void r5_request_app_quit(void);

/* Writes an error (fatal != 0) or a warning to the syslog. A fatal error is
 * also shown in a BAlert; the call returns when the person closes it. */
void r5_report_error(const char* text, int fatal);

/* Path helpers */
int r5_get_exe_dir(char* out, size_t out_size);
int r5_get_settings_dir(char* out, size_t out_size);

/* Monotonic time in milliseconds since boot (system_time() / 1000). */
int r5_milliseconds(void);

/* Clipboard text (caller must free() the returned string, or NULL). */
char* r5_get_clipboard_text(void);

/* Window + input callbacks */
typedef void (*r5_key_cb)(int q2_key, int down);
typedef void (*r5_mouse_delta_cb)(int dx, int dy);
typedef void (*r5_quit_cb)(void);

int r5_win_create(const char* title, int x, int y, int width, int height,
	int fullscreen, r5_key_cb key_cb, r5_mouse_delta_cb mouse_cb,
	r5_quit_cb quit_cb);
void r5_win_destroy(void);
void* r5_win_get_view(void);
void r5_win_get_size(int* out_w, int* out_h);
void r5_win_set_mouse_capture(int active);
void r5_win_pump_events(void);

/* Software renderer blit (8-bit indexed buffer -> B_RGB32 BBitmap).
 * palette_rgba is 256 * 4 bytes in R,G,B,A order (Quake II d_8to24table / sw_state.currentpalette). */
void r5_win_blit_8bit(const uint8_t* pixels, int width, int height,
	int rowbytes, const uint8_t* palette_rgba);

/* Sound (BSoundPlayer) */
int r5_snd_init(int speed, int channels, int samplebits, int samples,
	uint8_t** out_buffer);
int r5_snd_get_pos(void);
void r5_snd_lock(void);
void r5_snd_unlock(void);
void r5_snd_shutdown(void);

#ifdef __cplusplus
}
#endif

#endif /* R5_PLATFORM_H */
