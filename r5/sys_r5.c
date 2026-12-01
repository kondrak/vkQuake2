/*
 * SPDX-FileCopyrightText: 2026 R5OS Contributors
 * SPDX-License-Identifier: MIT
 *
 * System layer for vkQuake2 on R5 Operating System.
 */
#include <ctype.h>
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include "../qcommon/qcommon.h"
#include "../linux/glob.h"
#include "../linux/rw_linux.h"
#include "r5_platform.h"

cvar_t* nostdout;
unsigned sys_frame_time;
uid_t saved_euid;
qboolean stdin_active = true;
int curtime;

static void* game_library = NULL;

/* ======================================================================= */
/* Hunk allocator                                                          */
/* ======================================================================= */

static byte* membase;
static size_t maxhunksize;
static size_t curhunksize;

void*
Hunk_Begin(int maxsize)
{
	maxhunksize = (size_t)maxsize + sizeof(size_t);
	curhunksize = 0;
	membase = (byte*)mmap(0, maxhunksize, PROT_READ | PROT_WRITE,
		MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (membase == NULL || membase == (byte*)MAP_FAILED)
		Sys_Error("unable to virtual allocate %d bytes", maxsize);
	*((size_t*)membase) = curhunksize;
	return membase + sizeof(size_t);
}

void*
Hunk_Alloc(int size)
{
	byte* buf;
	size = (size + 31) & ~31;
	if (curhunksize + (size_t)size > maxhunksize)
		Sys_Error("Hunk_Alloc overflow");
	buf = membase + sizeof(size_t) + curhunksize;
	curhunksize += (size_t)size;
	return buf;
}

int
Hunk_End(void)
{
	size_t page_size = (size_t)sysconf(_SC_PAGESIZE);
	size_t old_size = (maxhunksize + page_size - 1) & ~(page_size - 1);
	size_t new_size = (curhunksize + sizeof(size_t) + page_size - 1) & ~(page_size - 1);
	if (new_size < old_size)
		munmap(membase + new_size, old_size - new_size);
	*((size_t*)membase) = curhunksize + sizeof(size_t);
	return (int)curhunksize;
}

void
Hunk_Free(void* base)
{
	if (base != NULL) {
		byte* m = ((byte*)base) - sizeof(size_t);
		if (munmap(m, *((size_t*)m)) != 0)
			Sys_Error("Hunk_Free: munmap failed (%d)", errno);
	}
}

/* ======================================================================= */
/* Time & Filesystem helpers                                               */
/* ======================================================================= */

int
Sys_Milliseconds(void)
{
	curtime = r5_milliseconds();
	return curtime;
}

void
Sys_Mkdir(char* path)
{
	mkdir(path, 0755);
}

char*
strlwr(char* s)
{
	char* orig = s;
	while (*s) {
		*s = (char)tolower((unsigned char)*s);
		s++;
	}
	return orig;
}

int
Sys_FileTime(char* path)
{
	struct stat buf;
	if (stat(path, &buf) == -1)
		return -1;
	return (int)buf.st_mtime;
}

static char findbase[MAX_OSPATH];
static char findpath[MAX_OSPATH];
static char findpattern[MAX_OSPATH];
static DIR* fdir = NULL;

static qboolean
CompareAttributes(char* path, char* name, unsigned musthave, unsigned canthave)
{
	struct stat st;
	char fn[MAX_OSPATH];

	if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0)
		return false;

	snprintf(fn, sizeof(fn), "%s/%s", path, name);
	if (stat(fn, &st) == -1)
		return false;

	if ((st.st_mode & S_IFDIR) && (canthave & SFF_SUBDIR))
		return false;
	if ((musthave & SFF_SUBDIR) && !(st.st_mode & S_IFDIR))
		return false;

	return true;
}

char*
Sys_FindFirst(char* path, unsigned musthave, unsigned canhave)
{
	struct dirent* d;
	char* p;

	if (fdir != NULL)
		Sys_Error("Sys_BeginFind without close");

	snprintf(findbase, sizeof(findbase), "%s", path);
	if ((p = strrchr(findbase, '/')) != NULL) {
		*p = 0;
		snprintf(findpattern, sizeof(findpattern), "%s", p + 1);
	} else {
		snprintf(findpattern, sizeof(findpattern), "*");
	}

	if (strcmp(findpattern, "*.*") == 0)
		snprintf(findpattern, sizeof(findpattern), "*");

	if ((fdir = opendir(findbase)) == NULL)
		return NULL;
	while ((d = readdir(fdir)) != NULL) {
		if (!*findpattern || glob_match(findpattern, d->d_name)) {
			if (CompareAttributes(findbase, d->d_name, musthave, canhave)) {
				snprintf(findpath, sizeof(findpath), "%s/%s", findbase, d->d_name);
				return findpath;
			}
		}
	}
	return NULL;
}

char*
Sys_FindNext(unsigned musthave, unsigned canhave)
{
	struct dirent* d;
	if (fdir == NULL)
		return NULL;
	while ((d = readdir(fdir)) != NULL) {
		if (!*findpattern || glob_match(findpattern, d->d_name)) {
			if (CompareAttributes(findbase, d->d_name, musthave, canhave)) {
				snprintf(findpath, sizeof(findpath), "%s/%s", findbase, d->d_name);
				return findpath;
			}
		}
	}
	return NULL;
}

void
Sys_FindClose(void)
{
	if (fdir != NULL)
		closedir(fdir);
	fdir = NULL;
}

/* ======================================================================= */
/* Console, Lifecycle, Game Library                                        */
/* ======================================================================= */

void
Sys_ConsoleOutput(char* string)
{
	if (nostdout && nostdout->value)
		return;
	fputs(string, stdout);
	fflush(stdout);
}

void
Sys_Printf(char* fmt, ...)
{
	va_list argptr;
	char text[1024];

	va_start(argptr, fmt);
	vsnprintf(text, sizeof(text), fmt, argptr);
	va_end(argptr);

	if (nostdout && nostdout->value)
		return;
	fputs(text, stdout);
	fflush(stdout);
}

void
Sys_Init(void)
{
}

void
Sys_Quit(void)
{
	CL_Shutdown();
	Qcommon_Shutdown();
	r5_request_app_quit();
	_exit(0);
}

void
Sys_Error(char* error, ...)
{
	static int inError = 0;
	va_list argptr;
	char string[1024];

	/* Format first: the format string and its arguments can live in
	 * ref_vk.so, and the shutdown below unloads it. */
	va_start(argptr, error);
	vsnprintf(string, sizeof(string), error, argptr);
	va_end(argptr);
	fprintf(stderr, "Error: %s\n", string);
	fflush(stderr);

	/* An error during the shutdown below: the first one was shown. */
	if (inError)
		_exit(1);
	inError = 1;

	/* The game is started from the Deskbar, where stderr is never seen:
	 * write the syslog and show the message, and only then shut down. */
	r5_report_error(string, 1);

	CL_Shutdown();
	Qcommon_Shutdown();
	r5_request_app_quit();
	_exit(1);
}

void
Sys_Warn(char* warning, ...)
{
	va_list argptr;
	char string[1024];

	va_start(argptr, warning);
	vsnprintf(string, sizeof(string), warning, argptr);
	va_end(argptr);
	fprintf(stderr, "Warning: %s", string);
	r5_report_error(string, 0);
}

char*
Sys_ConsoleInput(void)
{
	static char text[256];
	int len;
	fd_set fdset;
	struct timeval timeout;

	if (!dedicated || !dedicated->value)
		return NULL;
	if (!stdin_active)
		return NULL;

	FD_ZERO(&fdset);
	FD_SET(0, &fdset);
	timeout.tv_sec = 0;
	timeout.tv_usec = 0;
	if (select(1, &fdset, NULL, NULL, &timeout) == -1 || !FD_ISSET(0, &fdset))
		return NULL;

	len = (int)read(0, text, sizeof(text) - 1);
	if (len == 0) {
		stdin_active = false;
		return NULL;
	}
	if (len < 1)
		return NULL;
	text[len - 1] = 0;
	return text;
}

void
Sys_UnloadGame(void)
{
	if (game_library != NULL)
		dlclose(game_library);
	game_library = NULL;
}

void*
Sys_GetGameAPI(void* parms)
{
	void* (*GetGameAPI)(void*);
	char name[MAX_OSPATH];
	char exe_dir[MAX_OSPATH];
	char* path = NULL;
	const char* gamename = "game" CPUSTRING ".so";

	if (game_library != NULL)
		Com_Error(ERR_FATAL, "Sys_GetGameAPI without Sys_UnloadingGame");

	Com_Printf("------- Loading %s -------\n", gamename);

	/* 1. Try Quake II search paths (supports mods in user directory). */
	while ((path = FS_NextPath(path)) != NULL) {
		snprintf(name, sizeof(name), "%s/%s", path, gamename);
		game_library = dlopen(name, RTLD_LAZY);
		if (game_library != NULL) {
			Com_Printf("LoadLibrary (%s)\n", name);
			break;
		}
	}

	/* 2. Fall back to the application's installed baseq2/ directory. */
	if (game_library == NULL && r5_get_exe_dir(exe_dir, sizeof(exe_dir))) {
		snprintf(name, sizeof(name), "%s/" BASEDIRNAME "/%s", exe_dir, gamename);
		game_library = dlopen(name, RTLD_LAZY);
		if (game_library != NULL)
			Com_Printf("LoadLibrary (%s)\n", name);
	}

	if (game_library == NULL) {
		Com_Printf("LoadLibrary (%s) failed: %s\n", gamename, dlerror());
		return NULL;
	}

	GetGameAPI = (void* (*)(void*))dlsym(game_library, "GetGameAPI");
	if (GetGameAPI == NULL) {
		Sys_UnloadGame();
		return NULL;
	}
	return GetGameAPI(parms);
}

void
Sys_AppActivate(void)
{
}

void
Sys_SendKeyEvents(void)
{
#ifndef DEDICATED_ONLY
	if (KBD_Update_fp)
		KBD_Update_fp();
#endif
	sys_frame_time = (unsigned)Sys_Milliseconds();
}

char*
Sys_GetClipboardData(void)
{
	return r5_get_clipboard_text();
}

void
Sys_CopyProtect(void)
{
}

static int
r5_engine_main(int argc, char** argv, const char* basedir, const char* cddir)
{
	int oldtime, newtime, time;
	int extra = 0;
	char** new_argv;
	int new_argc = 0;
	int i;

	if (basedir != NULL && basedir[0] != '\0')
		extra += 3;
	if (cddir != NULL && cddir[0] != '\0')
		extra += 3;

	new_argv = (char**)calloc((size_t)(argc + extra + 1), sizeof(char*));
	if (new_argv == NULL)
		return 1;

	new_argv[new_argc++] = argv[0];
	if (basedir != NULL && basedir[0] != '\0') {
		new_argv[new_argc++] = "+set";
		new_argv[new_argc++] = "basedir";
		new_argv[new_argc++] = (char*)basedir;
	}
	if (cddir != NULL && cddir[0] != '\0') {
		new_argv[new_argc++] = "+set";
		new_argv[new_argc++] = "cddir";
		new_argv[new_argc++] = (char*)cddir;
	}
	for (i = 1; i < argc; i++)
		new_argv[new_argc++] = argv[i];
	new_argv[new_argc] = NULL;

	Qcommon_Init(new_argc, new_argv);
	nostdout = Cvar_Get("nostdout", "0", 0);

	oldtime = Sys_Milliseconds();
	for (;;) {
		do {
			newtime = Sys_Milliseconds();
			time = newtime - oldtime;
			if (time < 1)
				usleep(500);
		} while (time < 1);
		Qcommon_Frame(time);
		oldtime = newtime;
	}

	free(new_argv);
	return 0;
}

int
main(int argc, char** argv)
{
	saved_euid = geteuid();
	return r5_run_app(argc, argv, r5_engine_main);
}
