// wlgui - a small Wayland widget library.
//
// The API is C; the implementation is C++ but hidden behind opaque handles.
// Drawing is done with Cairo into the window's shared-memory buffer. The
// Cairo context passed to the draw callback is already scaled for the output,
// so all coordinates are logical pixels.

#ifndef WLGUI_H
#define WLGUI_H

#include <cairo.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct wgui_window wgui_window;
typedef struct wgui_ui wgui_ui;
typedef struct wgui_text_edit wgui_text_edit;

typedef struct wgui_rect {
	int x;
	int y;
	int width;
	int height;
} wgui_rect;

#define WGUI_TITLE_BAR_HEIGHT 36

typedef enum wgui_key {
	WGUI_KEY_TEXT = 0,
	WGUI_KEY_BACKSPACE,
	WGUI_KEY_DELETE,
	WGUI_KEY_LEFT,
	WGUI_KEY_RIGHT,
	WGUI_KEY_HOME,
	WGUI_KEY_END,
	WGUI_KEY_ESCAPE,
	WGUI_KEY_ENTER,
	WGUI_KEY_TAB,
	WGUI_KEY_OTHER
} wgui_key;

typedef enum wgui_mouse_button {
	WGUI_MOUSE_LEFT = 0,
	WGUI_MOUSE_RIGHT,
	WGUI_MOUSE_MIDDLE,
	WGUI_MOUSE_OTHER
} wgui_mouse_button;

typedef struct wgui_key_event {
	wgui_key key;
	// UTF-8 text for WGUI_KEY_TEXT. NUL-terminated and only valid for the
	// duration of the callback.
	const char* text;
	bool pressed;
	bool ctrl;
	bool shift;
	bool alt;
	bool super;
	uint32_t serial;
} wgui_key_event;

typedef struct wgui_pointer_event {
	int x; // logical surface coordinates
	int y;
	wgui_mouse_button button;
	bool pressed;
	uint32_t serial;
} wgui_pointer_event;

typedef void (*wgui_draw_fn)(cairo_t* cr, int width, int height, void* userdata);
typedef void (*wgui_resize_fn)(int width, int height, void* userdata);
typedef void (*wgui_key_fn)(const wgui_key_event* event, void* userdata);
typedef void (*wgui_pointer_fn)(const wgui_pointer_event* event, void* userdata);
typedef void (*wgui_close_fn)(void* userdata);
typedef void (*wgui_paste_fn)(const char* text, void* userdata);

typedef struct wgui_callbacks {
	wgui_draw_fn draw;
	wgui_resize_fn resize;
	wgui_key_fn key;
	wgui_pointer_fn pointer_motion;
	wgui_pointer_fn pointer_button;
	wgui_close_fn close;
} wgui_callbacks;

typedef struct wgui_window_options {
	const char* title; // copied; NULL keeps the default
	int width;
	int height;
	bool request_server_decoration;
	int keycode_offset; // -1 keeps the default (8, for KWin)
} wgui_window_options;

void wgui_window_options_init(wgui_window_options* options);

// Returns NULL on failure; wgui_last_error() describes the reason.
wgui_window* wgui_window_create(const wgui_window_options* options);
void wgui_window_destroy(wgui_window* window);
const char* wgui_last_error(void);

void wgui_window_set_callbacks(wgui_window* window,
	const wgui_callbacks* callbacks, void* userdata);
int wgui_window_run(wgui_window* window);
bool wgui_window_dispatch(wgui_window* window);
void wgui_window_request_redraw(wgui_window* window);

void wgui_window_set_title(wgui_window* window, const char* title);
void wgui_window_move(wgui_window* window, uint32_t serial);
void wgui_window_minimize(wgui_window* window);
void wgui_window_toggle_maximize(wgui_window* window);
void wgui_window_close(wgui_window* window);
bool wgui_window_is_maximized(const wgui_window* window);
bool wgui_window_server_decorated(const wgui_window* window);
int wgui_window_width(const wgui_window* window);
int wgui_window_height(const wgui_window* window);
int wgui_window_scale(const wgui_window* window);

bool wgui_window_supports_always_on_top(const wgui_window* window);
void wgui_window_set_always_on_top(wgui_window* window, bool on);

bool wgui_window_set_clipboard(wgui_window* window, const char* text);
// The paste callback runs later from the event loop when the clipboard data
// arrives. text is only valid during the callback; userdata must stay valid
// until then.
bool wgui_window_request_paste(wgui_window* window,
	wgui_paste_fn callback, void* userdata);

// Widgets ---------------------------------------------------------------
// One wgui_ui is attached to one window. Events are queued by the window and
// claimed by widgets while drawing; unclaimed events go to the app callbacks.

wgui_ui* wgui_ui_create(wgui_window* window);
void wgui_ui_destroy(wgui_ui* ui);
void wgui_ui_begin(wgui_ui* ui, cairo_t* cr, int width, int height);
void wgui_ui_end(wgui_ui* ui);
void wgui_ui_focus(wgui_ui* ui, wgui_text_edit* edit);

wgui_text_edit* wgui_text_edit_create(void);
void wgui_text_edit_destroy(wgui_text_edit* edit);
void wgui_text_edit_set_text(wgui_text_edit* edit, const char* text);
const char* wgui_text_edit_get_text(const wgui_text_edit* edit);
void wgui_text_edit_set_max_length(wgui_text_edit* edit, size_t max_length);
void wgui_text_edit_set_read_only(wgui_text_edit* edit, bool read_only);

typedef struct wgui_combo wgui_combo;
wgui_combo* wgui_combo_create(int selected);
void wgui_combo_destroy(wgui_combo* combo);
int wgui_combo_selected(const wgui_combo* combo);

void wgui_label(wgui_ui* ui, wgui_rect rect, const char* text);
bool wgui_button(wgui_ui* ui, wgui_rect rect, const char* label);
bool wgui_checkbox(wgui_ui* ui, wgui_rect rect, const char* label, bool* checked);
bool wgui_dropdown(wgui_ui* ui, wgui_rect rect, const char* const* items,
	int item_count, wgui_combo* combo);
bool wgui_text_input(wgui_ui* ui, wgui_rect rect, wgui_text_edit* edit);
void wgui_text_view(wgui_ui* ui, wgui_rect rect, wgui_text_edit* view);
void wgui_title_bar(wgui_ui* ui, wgui_window* window, wgui_rect rect,
	const char* title);

#ifdef __cplusplus
}
#endif

#endif // WLGUI_H
