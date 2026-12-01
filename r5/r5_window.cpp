/*
 * SPDX-FileCopyrightText: 2026 R5OS Contributors
 * SPDX-License-Identifier: MIT
 *
 * BWindow / BView host for vkQuake2 on R5:
 * - Provides a BView* for VK_RFIVE_view_surface (Vulkan)
 * - Provides 8-bit paletted BBitmap blitting for ref_soft (software fallback)
 * - Translates Haiku keyboard, mouse button, mouse wheel, and relative mouse
 *   motion (cursor hide + warp to center) into Quake II input events.
 */
#include "r5_platform.h"

#include <Application.h>
#include <Bitmap.h>
#include <Cursor.h>
#include <InterfaceDefs.h>
#include <Locker.h>
#include <Message.h>
#include <Screen.h>
#include <View.h>
#include <Window.h>
#include <WindowScreen.h>

#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Quake II key constants (matching client/keys.h). */
enum {
	Q2_K_TAB        = 9,
	Q2_K_ENTER      = 13,
	Q2_K_ESCAPE     = 27,
	Q2_K_SPACE      = 32,
	Q2_K_BACKSPACE  = 127,
	Q2_K_UPARROW    = 128,
	Q2_K_DOWNARROW  = 129,
	Q2_K_LEFTARROW  = 130,
	Q2_K_RIGHTARROW = 131,
	Q2_K_ALT        = 132,
	Q2_K_CTRL       = 133,
	Q2_K_SHIFT      = 134,
	Q2_K_F1         = 135,
	Q2_K_F2         = 136,
	Q2_K_F3         = 137,
	Q2_K_F4         = 138,
	Q2_K_F5         = 139,
	Q2_K_F6         = 140,
	Q2_K_F7         = 141,
	Q2_K_F8         = 142,
	Q2_K_F9         = 143,
	Q2_K_F10        = 144,
	Q2_K_F11        = 145,
	Q2_K_F12        = 146,
	Q2_K_INS        = 147,
	Q2_K_DEL        = 148,
	Q2_K_PGDN       = 149,
	Q2_K_PGUP       = 150,
	Q2_K_HOME       = 151,
	Q2_K_END        = 152,
	Q2_K_MOUSE1     = 200,
	Q2_K_MOUSE2     = 201,
	Q2_K_MOUSE3     = 202,
	Q2_K_MWHEELDOWN = 239,
	Q2_K_MWHEELUP   = 240,
	Q2_K_PAUSE      = 255
};

struct QueuedEvent {
	enum Type { KEY, MOUSE_DELTA, QUIT } type;
	int a;
	int b;
};

static const int kMaxQueuedEvents = 512;

static BLocker gEventLock("vkq2_events");
static QueuedEvent gEventQueue[kMaxQueuedEvents];
static int gEventHead = 0;
static int gEventTail = 0;

static r5_key_cb gKeyCb = NULL;
static r5_mouse_delta_cb gMouseCb = NULL;
static r5_quit_cb gQuitCb = NULL;

static void
push_event(QueuedEvent::Type type, int a, int b)
{
	gEventLock.Lock();
	int next = (gEventTail + 1) % kMaxQueuedEvents;
	if (next != gEventHead) {
		gEventQueue[gEventTail].type = type;
		gEventQueue[gEventTail].a = a;
		gEventQueue[gEventTail].b = b;
		gEventTail = next;
	}
	gEventLock.Unlock();
}

static int
translate_haiku_key(int32 keyCode, const char* bytes, int32 numBytes)
{
	/* Function keys (Haiku raw key codes from InterfaceDefs.h / B_FUNCTION_KEY) */
	if (numBytes == 1 && (uint8_t)bytes[0] == B_FUNCTION_KEY) {
		switch (keyCode) {
			case B_F1_KEY: return Q2_K_F1;
			case B_F2_KEY: return Q2_K_F2;
			case B_F3_KEY: return Q2_K_F3;
			case B_F4_KEY: return Q2_K_F4;
			case B_F5_KEY: return Q2_K_F5;
			case B_F6_KEY: return Q2_K_F6;
			case B_F7_KEY: return Q2_K_F7;
			case B_F8_KEY: return Q2_K_F8;
			case B_F9_KEY: return Q2_K_F9;
			case B_F10_KEY: return Q2_K_F10;
			case B_F11_KEY: return Q2_K_F11;
			case B_F12_KEY: return Q2_K_F12;
			case B_PAUSE_KEY: return Q2_K_PAUSE;
			default: return 0;
		}
	}

	if (numBytes >= 1) {
		uint8_t ch = (uint8_t)bytes[0];
		switch (ch) {
			case B_ESCAPE: return Q2_K_ESCAPE;
			case B_RETURN: return Q2_K_ENTER;
			case B_TAB: return Q2_K_TAB;
			case B_SPACE: return Q2_K_SPACE;
			case B_BACKSPACE: return Q2_K_BACKSPACE;
			case B_UP_ARROW: return Q2_K_UPARROW;
			case B_DOWN_ARROW: return Q2_K_DOWNARROW;
			case B_LEFT_ARROW: return Q2_K_LEFTARROW;
			case B_RIGHT_ARROW: return Q2_K_RIGHTARROW;
			case B_INSERT: return Q2_K_INS;
			case B_DELETE: return Q2_K_DEL;
			case B_HOME: return Q2_K_HOME;
			case B_END: return Q2_K_END;
			case B_PAGE_UP: return Q2_K_PGUP;
			case B_PAGE_DOWN: return Q2_K_PGDN;
			default:
				if (ch >= 32 && ch < 127)
					return tolower(ch);
				break;
		}
	}
	return 0;
}

class R5QuakeView : public BView {
public:
	R5QuakeView(BRect frame)
		: BView(frame, "vkquake2", B_FOLLOW_ALL, B_WILL_DRAW),
		  fSoftBitmap(NULL),
		  fMouseCaptured(false),
		  fLastButtons(0),
		  fLastModifiers(0),
		  fIgnoreNextWarp(false)
	{
		SetViewColor(B_TRANSPARENT_COLOR);
	}

	virtual ~R5QuakeView()
	{
		delete fSoftBitmap;
		fSoftBitmap = NULL;
	}

	virtual void AttachedToWindow()
	{
		BView::AttachedToWindow();
		MakeFocus(true);
	}

	virtual void Draw(BRect updateRect)
	{
		if (fSoftBitmap != NULL) {
			DrawBitmap(fSoftBitmap, fSoftBitmap->Bounds(), Bounds());
		} else {
			/* Vulkan WSI draws directly to this BView; nothing to paint. */
			(void)updateRect;
		}
	}

	void Blit8Bit(const uint8_t* pixels, int width, int height,
		int rowbytes, const uint8_t* paletteRgba)
	{
		if (pixels == NULL || paletteRgba == NULL || width <= 0 || height <= 0)
			return;

		if (fSoftBitmap == NULL
			|| (int)fSoftBitmap->Bounds().IntegerWidth() + 1 != width
			|| (int)fSoftBitmap->Bounds().IntegerHeight() + 1 != height) {
			delete fSoftBitmap;
			fSoftBitmap = new BBitmap(BRect(0, 0, width - 1, height - 1), B_RGB32);
		}
		if (fSoftBitmap->InitCheck() != B_OK)
			return;

		uint32_t lut[256];
		for (int i = 0; i < 256; i++) {
			uint8_t r = paletteRgba[i * 4 + 0];
			uint8_t g = paletteRgba[i * 4 + 1];
			uint8_t b = paletteRgba[i * 4 + 2];
			lut[i] = ((uint32_t)0xFF << 24) | ((uint32_t)r << 16)
				| ((uint32_t)g << 8) | (uint32_t)b;
		}

		uint8_t* dstBase = (uint8_t*)fSoftBitmap->Bits();
		int32 dstStride = fSoftBitmap->BytesPerRow();
		for (int y = 0; y < height; y++) {
			const uint8_t* srcRow = pixels + y * rowbytes;
			uint32_t* dstRow = (uint32_t*)(dstBase + y * dstStride);
			for (int x = 0; x < width; x++)
				dstRow[x] = lut[srcRow[x]];
		}

		DrawBitmap(fSoftBitmap, fSoftBitmap->Bounds(), Bounds());
		Sync();
	}

	void SetMouseCapture(bool active)
	{
		if (fMouseCaptured == active)
			return;
		fMouseCaptured = active;
		if (active) {
			if (be_app != NULL) {
				BCursor blank(B_CURSOR_ID_NO_CURSOR);
				be_app->SetCursor(&blank);
			}
			_WarpToCenter();
		} else {
			if (be_app != NULL)
				be_app->SetCursor(B_CURSOR_SYSTEM_DEFAULT);
		}
	}

	virtual void KeyDown(const char* bytes, int32 numBytes)
	{
		BMessage* msg = Window()->CurrentMessage();
		int32 keyCode = 0;
		if (msg != NULL)
			msg->FindInt32("key", &keyCode);
		int q2key = translate_haiku_key(keyCode, bytes, numBytes);
		if (q2key > 0)
			push_event(QueuedEvent::KEY, q2key, 1);
	}

	virtual void KeyUp(const char* bytes, int32 numBytes)
	{
		BMessage* msg = Window()->CurrentMessage();
		int32 keyCode = 0;
		if (msg != NULL)
			msg->FindInt32("key", &keyCode);
		int q2key = translate_haiku_key(keyCode, bytes, numBytes);
		if (q2key > 0)
			push_event(QueuedEvent::KEY, q2key, 0);
	}

	void HandleModifiersChanged(int32 mods)
	{
		int32 changed = mods ^ fLastModifiers;
		fLastModifiers = mods;
		if (changed & B_SHIFT_KEY)
			push_event(QueuedEvent::KEY, Q2_K_SHIFT, (mods & B_SHIFT_KEY) ? 1 : 0);
		if (changed & B_CONTROL_KEY)
			push_event(QueuedEvent::KEY, Q2_K_CTRL, (mods & B_CONTROL_KEY) ? 1 : 0);
		if (changed & B_COMMAND_KEY)
			push_event(QueuedEvent::KEY, Q2_K_ALT, (mods & B_COMMAND_KEY) ? 1 : 0);
	}

	virtual void MouseDown(BPoint where)
	{
		(void)where;
		MakeFocus(true);
		SetMouseEventMask(B_POINTER_EVENTS, B_LOCK_WINDOW_FOCUS);
		_UpdateMouseButtons();
	}

	virtual void MouseUp(BPoint where)
	{
		(void)where;
		_UpdateMouseButtons();
	}

	virtual void MouseMoved(BPoint where, uint32 transit, const BMessage* dragMessage)
	{
		(void)transit;
		(void)dragMessage;
		if (!fMouseCaptured || !Window()->IsActive())
			return;

		BRect b = Bounds();
		BPoint center(floorf(b.Width() * 0.5f), floorf(b.Height() * 0.5f));
		int dx = (int)(where.x - center.x);
		int dy = (int)(where.y - center.y);
		if (fIgnoreNextWarp && dx == 0 && dy == 0) {
			fIgnoreNextWarp = false;
			return;
		}
		if (dx != 0 || dy != 0) {
			push_event(QueuedEvent::MOUSE_DELTA, dx, dy);
			_WarpToCenter();
		}
	}

	virtual void MessageReceived(BMessage* message)
	{
		if (message->what == B_MOUSE_WHEEL_CHANGED) {
			float dy = 0.0f;
			if (message->FindFloat("be:wheel_delta_y", &dy) == B_OK) {
				if (dy < 0.0f) {
					push_event(QueuedEvent::KEY, Q2_K_MWHEELUP, 1);
					push_event(QueuedEvent::KEY, Q2_K_MWHEELUP, 0);
				} else if (dy > 0.0f) {
					push_event(QueuedEvent::KEY, Q2_K_MWHEELDOWN, 1);
					push_event(QueuedEvent::KEY, Q2_K_MWHEELDOWN, 0);
				}
			}
			return;
		}
		BView::MessageReceived(message);
	}

private:
	void _WarpToCenter()
	{
		BRect b = Bounds();
		BPoint center(floorf(b.Width() * 0.5f), floorf(b.Height() * 0.5f));
		BPoint screenPt = ConvertToScreen(center);
		fIgnoreNextWarp = true;
		set_mouse_position((int32)screenPt.x, (int32)screenPt.y);
	}

	void _UpdateMouseButtons()
	{
		BPoint pt;
		uint32 buttons = 0;
		GetMouse(&pt, &buttons, false);
		uint32 changed = buttons ^ fLastButtons;
		fLastButtons = buttons;
		if (changed & B_PRIMARY_MOUSE_BUTTON)
			push_event(QueuedEvent::KEY, Q2_K_MOUSE1, (buttons & B_PRIMARY_MOUSE_BUTTON) ? 1 : 0);
		if (changed & B_SECONDARY_MOUSE_BUTTON)
			push_event(QueuedEvent::KEY, Q2_K_MOUSE2, (buttons & B_SECONDARY_MOUSE_BUTTON) ? 1 : 0);
		if (changed & B_TERTIARY_MOUSE_BUTTON)
			push_event(QueuedEvent::KEY, Q2_K_MOUSE3, (buttons & B_TERTIARY_MOUSE_BUTTON) ? 1 : 0);
	}

	BBitmap*	fSoftBitmap;
	bool		fMouseCaptured;
	uint32		fLastButtons;
	int32		fLastModifiers;
	bool		fIgnoreNextWarp;
};

class R5QuakeWindow : public BWindow {
public:
	R5QuakeWindow(BRect frame, const char* title, bool fullscreen)
		: BWindow(frame, title,
			fullscreen ? B_NO_BORDER_WINDOW_LOOK : B_TITLED_WINDOW_LOOK,
			B_NORMAL_WINDOW_FEEL,
			B_NOT_RESIZABLE | B_NOT_ZOOMABLE | B_ASYNCHRONOUS_CONTROLS),
		  fView(NULL),
		  fAllowQuit(false)
	{
		fView = new R5QuakeView(Bounds());
		AddChild(fView);
	}

	R5QuakeView* View() const { return fView; }

	void AllowQuit() { fAllowQuit = true; }

	virtual void MessageReceived(BMessage* message)
	{
		if (message->what == B_MODIFIERS_CHANGED) {
			int32 mods = 0;
			if (message->FindInt32("modifiers", &mods) == B_OK && fView != NULL)
				fView->HandleModifiersChanged(mods);
			return;
		}
		BWindow::MessageReceived(message);
	}

	virtual void WindowActivated(bool active)
	{
		BWindow::WindowActivated(active);
		if (!active && fView != NULL)
			fView->SetMouseCapture(false);
	}

	virtual bool QuitRequested()
	{
		if (fAllowQuit)
			return true;
		push_event(QueuedEvent::QUIT, 0, 0);
		return false;
	}

private:
	R5QuakeView*	fView;
	bool			fAllowQuit;
};

static R5QuakeWindow* gWindow = NULL;

extern "C" {

int
r5_win_create(const char* title, int x, int y, int width, int height,
	int fullscreen, r5_key_cb key_cb, r5_mouse_delta_cb mouse_cb,
	r5_quit_cb quit_cb)
{
	r5_win_destroy();

	gKeyCb = key_cb;
	gMouseCb = mouse_cb;
	gQuitCb = quit_cb;

	gEventLock.Lock();
	gEventHead = 0;
	gEventTail = 0;
	gEventLock.Unlock();

	BRect frame;
	if (fullscreen) {
		BScreen screen;
		frame = screen.IsValid() ? screen.Frame() : BRect(0, 0, width - 1, height - 1);
	} else {
		if (x < 20) x = 60;
		if (y < 30) y = 50;
		frame.Set(x, y, x + width - 1, y + height - 1);
	}

	gWindow = new R5QuakeWindow(frame, title ? title : "vkQuake2", fullscreen != 0);
	gWindow->Show();
	return 1;
}

void
r5_win_destroy(void)
{
	if (gWindow != NULL) {
		if (gWindow->Lock()) {
			if (gWindow->View() != NULL)
				gWindow->View()->SetMouseCapture(false);
			gWindow->AllowQuit();
			gWindow->Quit();
		}
		gWindow = NULL;
	}
}

void*
r5_win_get_view(void)
{
	if (gWindow == NULL)
		return NULL;
	void* view = NULL;
	if (gWindow->Lock()) {
		view = gWindow->View();
		gWindow->Unlock();
	}
	return view;
}

void
r5_win_get_size(int* out_w, int* out_h)
{
	if (gWindow == NULL)
		return;
	if (gWindow->Lock()) {
		BRect b = gWindow->Bounds();
		if (out_w != NULL)
			*out_w = (int)b.IntegerWidth() + 1;
		if (out_h != NULL)
			*out_h = (int)b.IntegerHeight() + 1;
		gWindow->Unlock();
	}
}

void
r5_win_set_mouse_capture(int active)
{
	if (gWindow == NULL)
		return;
	if (gWindow->Lock()) {
		if (gWindow->View() != NULL)
			gWindow->View()->SetMouseCapture(active != 0);
		gWindow->Unlock();
	}
}

void
r5_win_pump_events(void)
{
	for (;;) {
		QueuedEvent ev;
		bool have = false;
		gEventLock.Lock();
		if (gEventHead != gEventTail) {
			ev = gEventQueue[gEventHead];
			gEventHead = (gEventHead + 1) % kMaxQueuedEvents;
			have = true;
		}
		gEventLock.Unlock();
		if (!have)
			break;
		switch (ev.type) {
			case QueuedEvent::KEY:
				if (gKeyCb != NULL)
					gKeyCb(ev.a, ev.b);
				break;
			case QueuedEvent::MOUSE_DELTA:
				if (gMouseCb != NULL)
					gMouseCb(ev.a, ev.b);
				break;
			case QueuedEvent::QUIT:
				if (gQuitCb != NULL)
					gQuitCb();
				break;
		}
	}
}

void
r5_win_blit_8bit(const uint8_t* pixels, int width, int height,
	int rowbytes, const uint8_t* palette_rgba)
{
	if (gWindow == NULL)
		return;
	if (gWindow->Lock()) {
		if (gWindow->View() != NULL)
			gWindow->View()->Blit8Bit(pixels, width, height, rowbytes, palette_rgba);
		gWindow->Unlock();
	}
}

} /* extern "C" */
