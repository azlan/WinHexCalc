// Internal C++ definitions shared by the wlgui implementation files.

#ifndef WLGUI_INTERNAL_H
#define WLGUI_INTERNAL_H

#include "wlgui/wlgui.h"

#include <wayland-client.h>
#include "xdg-shell-protocol.h"
#include "xdg-decoration-protocol.h"
#include "plasma-window-management-protocol.h"

#include <cairo.h>
#include <xkbcommon/xkbcommon.h>

#include <deque>
#include <functional>
#include <map>
#include <string>
#include <vector>

struct wgui_output {
	wl_output* output = nullptr;
	int scale = 1;
};

struct wgui_buffer {
	wl_buffer* buffer = nullptr;
	void* data = nullptr;
	size_t size = 0;
	int fd = -1;
	bool busy = false;
};

struct wgui_window {
	wl_display* display = nullptr;
	wl_registry* registry = nullptr;
	wl_compositor* compositor = nullptr;
	wl_shm* shm = nullptr;
	wl_seat* seat = nullptr;
	xdg_wm_base* wmBase = nullptr;
	zxdg_decoration_manager_v1* decorationManager = nullptr;
	zxdg_toplevel_decoration_v1* decoration = nullptr;
	org_kde_plasma_window_management* plasmaManager = nullptr;
	org_kde_plasma_window* plasmaWindow = nullptr;
	std::string lastWindowUuid;
	bool captureWindowUuid = false;

	wl_surface* surface = nullptr;
	xdg_surface* xdgSurface = nullptr;
	xdg_toplevel* toplevel = nullptr;
	wl_keyboard* keyboard = nullptr;
	wl_pointer* pointer = nullptr;

	wl_data_device_manager* dataManager = nullptr;
	wl_data_device* dataDevice = nullptr;
	wl_data_offer* pendingOffer = nullptr;
	wl_data_offer* selectionOffer = nullptr;
	std::map<wl_data_offer*, std::vector<std::string>> offerMimeTypes;
	std::vector<std::string> selectionMimeTypes;
	wl_data_source* clipboardSource = nullptr;
	std::string clipboardText;
	uint32_t lastSerial = 0;

	int width = 640;
	int height = 480;
	int scale = 1;
	wl_output* currentOutput = nullptr;
	std::deque<wgui_output> outputs;

	bool running = true;
	bool alwaysOnTop = false;
	bool serverDecorated = false;
	bool maximized = false;
	bool redrawPending = true;

	int pointerX = 0;
	int pointerY = 0;

	// deque keeps element addresses stable for wl_buffer user data.
	std::deque<wgui_buffer> buffers;

	xkb_context* xkbContext = nullptr;
	xkb_keymap* xkbKeymap = nullptr;
	xkb_state* xkbState = nullptr;
	int keycodeOffset = 8;
	bool shift = false;
	bool ctrl = false;
	bool alt = false;
	bool super = false;

	wgui_callbacks callbacks = {};
	void* userdata = nullptr;

	wgui_ui* ui = nullptr;

	int pasteFd = -1;
	std::string pasteBuffer;
	wgui_paste_fn pasteCallback = nullptr;
	void* pasteUserdata = nullptr;
};

struct wgui_text_edit {
	std::string text;
	size_t cursor = 0;
	size_t anchor = 0;
	size_t maxLength = 0; // 0 = unlimited
	bool readOnly = false;
	bool multiline = false;
	bool dragging = false;
	bool dirty = false;
};

struct wgui_popup_item {
	std::string label;
	std::function<void()> action;
};

struct wgui_combo {
	int selected = 0;
	bool changed = false;
};

struct wgui_ui_event {
	enum Type { Key, Motion, Button } type = Key;
	wgui_key_event key = {};
	wgui_pointer_event pointer = {};
	std::string text;
	bool consumed = false;
};

struct wgui_ui {
	wgui_window* window = nullptr;
	cairo_t* cr = nullptr;
	int width = 0;
	int height = 0;
	bool frame = false;

	std::deque<wgui_ui_event> events;
	wgui_text_edit* focused = nullptr;
	std::vector<wgui_text_edit*> textEdits;
	std::vector<wgui_text_edit*> nextTextEdits;

	bool popupOpen = false;
	int popupX = 0;
	int popupY = 0;
	int popupWidth = 0;
	int popupHeight = 0;
	int popupHover = -1;
	std::vector<wgui_popup_item> popupItems;
};

namespace wlgui {

void setError(const char* message);
void requestRedraw(wgui_window* window);
void redraw(wgui_window* window);
void initSeat(wgui_window* window);

void queueKey(wgui_window* window, const wgui_key_event& event,
	const std::string& text);
void queuePointerMotion(wgui_window* window, int x, int y);
void queuePointerButton(wgui_window* window,
	const wgui_pointer_event& event);

bool setClipboard(wgui_window* window, const std::string& text);
bool requestPaste(wgui_window* window, wgui_paste_fn callback, void* userdata);

// Text helpers (UTF-8 aware byte offsets).
size_t previousCodepoint(const std::string& text, size_t pos);
size_t nextCodepoint(const std::string& text, size_t pos);
void textSelection(const wgui_text_edit& edit, size_t* from, size_t* to);
void deleteSelection(wgui_text_edit* edit);
void insertText(wgui_text_edit* edit, const std::string& text);
void copySelection(wgui_window* window, wgui_text_edit* edit);
void cutSelection(wgui_window* window, wgui_text_edit* edit);
void pasteInto(wgui_window* window, wgui_text_edit* edit);
void selectAll(wgui_text_edit* edit);

} // namespace wlgui

#endif // WLGUI_INTERNAL_H
