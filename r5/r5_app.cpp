/*
 * SPDX-FileCopyrightText: 2026 R5OS Contributors
 * SPDX-License-Identifier: MIT
 *
 * BApplication host, path helpers, monotonic timer, and clipboard for vkQuake2 on R5.
 */
#include "r5_platform.h"
/* Optional R5 First-Start hooks: weak defaults allow standalone builds;
 * R5 packaging links its own r5_first_start.cpp to override these. */
class BString;
__attribute__((weak)) bool
r5_find_existing_game_data(BString& outBasedir, BString& outCddir)
{
	(void)outBasedir;
	(void)outCddir;
	return true;
}

__attribute__((weak)) bool
r5_run_first_start_dialog(BString& outBasedir, BString& outCddir)
{
	(void)outBasedir;
	(void)outCddir;
	return false;
}

#include <Alert.h>
#include <Application.h>
#include <Clipboard.h>
#include <Directory.h>
#include <FindDirectory.h>
#include <Message.h>
#include <OS.h>
#include <Path.h>
#include <String.h>
#include <image.h>

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <syslog.h>

static const uint32 kMsgEngineDone = 'q2dn';
static const uint32 kMsgDataReady = 'q2rd';
static const uint32 kMsgDataCancelled = 'q2cn';

static bool
has_cli_arg(int argc, char** argv, const char* needle)
{
	for (int i = 1; i < argc; i++) {
		if (argv[i] != NULL && strcmp(argv[i], needle) == 0)
			return true;
	}
	return false;
}

class R5QuakeApp : public BApplication {
public:
	R5QuakeApp(int argc, char** argv, r5_engine_main_fn engineMain)
		: BApplication("application/x-vnd.R5OS-vkQuake2"),
		  fArgc(argc),
		  fArgv(argv),
		  fEngineMain(engineMain),
		  fEngineThread(),
		  fEngineRunning(false),
		  fExitCode(0)
	{
	}

	virtual void ReadyToRun()
	{
		BString basedir;
		BString cddir;

		/* If the user explicitly passed +set basedir or +set dedicated 1,
		 * skip the first-start dialog. */
		bool skipDialog = has_cli_arg(fArgc, fArgv, "basedir")
			|| has_cli_arg(fArgc, fArgv, "dedicated");

		if (skipDialog || r5_find_existing_game_data(basedir, cddir)) {
			_StartEngine(basedir, cddir);
			return;
		}

		/* Show the First-Start window; it will post kMsgDataReady or
		 * kMsgDataCancelled to be_app when finished. */
		if (!r5_run_first_start_dialog(basedir, cddir)) {
			fExitCode = 0;
			Quit();
		}
	}

	virtual void MessageReceived(BMessage* message)
	{
		switch (message->what) {
			case kMsgDataReady: {
				BString basedir;
				BString cddir;
				message->FindString("basedir", &basedir);
				message->FindString("cddir", &cddir);
				_StartEngine(basedir, cddir);
				break;
			}
			case kMsgDataCancelled:
				fExitCode = 0;
				Quit();
				break;
			case kMsgEngineDone:
				fExitCode = message->GetInt32("code", 0);
				Quit();
				break;
			default:
				BApplication::MessageReceived(message);
				break;
		}
	}

	int JoinEngine()
	{
		if (fEngineRunning) {
			pthread_join(fEngineThread, NULL);
			fEngineRunning = false;
		}
		return fExitCode;
	}

private:
	void _StartEngine(const BString& basedir, const BString& cddir)
	{
		if (fEngineRunning)
			return;
		fBasedir = basedir;
		fCddir = cddir;
		fEngineRunning = true;

		/* Quake II allocates >256 KB stack frames (e.g. FS_LoadPackFile's
		 * dpackfile_t info[4096]), which overflows Haiku's default 256 KB
		 * spawn_thread() stack. Give the engine thread an 8 MB stack. */
		pthread_attr_t attr;
		pthread_attr_init(&attr);
		pthread_attr_setstacksize(&attr, 8 * 1024 * 1024);
		int rc = pthread_create(&fEngineThread, &attr, _EngineThreadEntry, this);
		pthread_attr_destroy(&attr);
		if (rc != 0) {
			fEngineRunning = false;
			fExitCode = 1;
			Quit();
			return;
		}
	}

	static void* _EngineThreadEntry(void* cookie)
	{
		R5QuakeApp* self = static_cast<R5QuakeApp*>(cookie);
		int code = self->fEngineMain(self->fArgc, self->fArgv,
			self->fBasedir.Length() > 0 ? self->fBasedir.String() : NULL,
			self->fCddir.Length() > 0 ? self->fCddir.String() : NULL);
		BMessage done(kMsgEngineDone);
		done.AddInt32("code", code);
		if (be_app != NULL)
			be_app->PostMessage(&done);
		return NULL;
	}

	int					fArgc;
	char**				fArgv;
	r5_engine_main_fn	fEngineMain;
	pthread_t			fEngineThread;
	bool				fEngineRunning;
	int					fExitCode;
	BString				fBasedir;
	BString				fCddir;
};

extern "C" {

int
r5_run_app(int argc, char** argv, r5_engine_main_fn engine_main)
{
	R5QuakeApp app(argc, argv, engine_main);
	app.Run();
	return app.JoinEngine();
}

void
r5_request_app_quit(void)
{
	if (be_app != NULL)
		be_app->PostMessage(B_QUIT_REQUESTED);
}

void
r5_report_error(const char* text, int fatal)
{
	if (text == NULL)
		text = "";
	syslog(fatal ? LOG_ERR : LOG_WARNING, "vkQuake2: %s: %s",
		fatal ? "error" : "warning", text);
	if (!fatal || be_app == NULL)
		return;

	/* The game window may hold the mouse; give it back for the alert. */
	r5_win_set_mouse_capture(0);

	BString message("vkQuake2 has to stop because of this error:\n\n");
	message << text;
	BAlert* alert = new BAlert("vkQuake2", message.String(), "OK", NULL,
		NULL, B_WIDTH_AS_USUAL, B_STOP_ALERT);
	alert->SetFlags(alert->Flags() | B_CLOSE_ON_ESCAPE);
	alert->Go();
}

int
r5_get_exe_dir(char* out, size_t out_size)
{
	if (out == NULL || out_size == 0)
		return 0;

	image_info info;
	int32 cookie = 0;
	while (get_next_image_info(B_CURRENT_TEAM, &cookie, &info) == B_OK) {
		if (info.type == B_APP_IMAGE) {
			BPath path(info.name);
			BPath parent;
			if (path.GetParent(&parent) == B_OK) {
				snprintf(out, out_size, "%s", parent.Path());
				return 1;
			}
		}
	}
	return 0;
}

int
r5_get_settings_dir(char* out, size_t out_size)
{
	if (out == NULL || out_size == 0)
		return 0;

	BPath path;
	if (find_directory(B_USER_SETTINGS_DIRECTORY, &path, true) != B_OK)
		return 0;
	if (path.Append("vkQuake2") != B_OK)
		return 0;
	create_directory(path.Path(), 0755);
	snprintf(out, out_size, "%s", path.Path());
	return 1;
}

int
r5_milliseconds(void)
{
	static bigtime_t base = 0;
	bigtime_t now = system_time();
	if (base == 0)
		base = now;
	return (int)((now - base) / 1000);
}

char*
r5_get_clipboard_text(void)
{
	if (be_clipboard == NULL || !be_clipboard->Lock())
		return NULL;

	char* result = NULL;
	BMessage* data = be_clipboard->Data();
	if (data != NULL) {
		const char* text = NULL;
		ssize_t len = 0;
		if (data->FindData("text/plain", B_MIME_TYPE,
				(const void**)&text, &len) == B_OK && text != NULL && len > 0) {
			result = (char*)malloc((size_t)len + 1);
			if (result != NULL) {
				memcpy(result, text, (size_t)len);
				result[len] = '\0';
			}
		}
	}
	be_clipboard->Unlock();
	return result;
}

} /* extern "C" */
