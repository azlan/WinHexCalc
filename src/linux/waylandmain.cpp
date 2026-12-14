// WinHexCalc -- Linux (Wayland) front end, built on the wlgui
// widget library (see wlgui/wlgui.h). All Wayland, keyboard and
// clipboard details live in wlgui; this file only lays out the
// widgets and reacts to edits in them.

#include <cairo.h>
#include "wlgui/wlgui.h"

#include "hexcalc.h"
#include "outputformat.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

// Window size in pixels, and the longest input accepted, in
// characters.
const int kWindowWidth = 630;
const int kWindowHeight = 400;
const int kMaxInputLength = 200;

// Everything this front end owns: the wgui window and UI objects,
// the input/output text edits, the bit-width dropdown, and the
// checkbox state. Everything is kept in one struct because wlgui
// passes a single userdata pointer to the draw callback.
struct CalculatorApp {
	wgui_window* window = nullptr;
	wgui_ui* ui = nullptr;
	wgui_text_edit* input = nullptr;
	wgui_text_edit* output = nullptr;
	wgui_combo* bitWidthDropdown = nullptr;
	bool alwaysOnTop = false;
};

const char* kBitWidthLabels[] = { "16-bit", "32-bit", "64-bit" };

// The width picked in the dropdown, in bits: index 0, 1, 2 means
// 16, 32, 64 (64 is also the fallback for anything unexpected).
int selectedBitWidth(const CalculatorApp& app) {
	switch (wgui_combo_selected(app.bitWidthDropdown)) {
	case 0: return 16;
	case 1: return 32;
	default: return 64;
	}
}

void updateOutput(CalculatorApp& app) {
	const char* input = wgui_text_edit_get_text(app.input);
	// Nothing typed (yet): clear the output and stop.
	if (!input || !*input) {
		wgui_text_edit_set_text(app.output, "");
		return;
	}

	// Eval() takes a mutable char*, while the text edit owns its
	// string, so copy the input into our own buffer first. (The
	// error position reported by Eval() points into this buffer,
	// so the error message below needs its own buffer.)
	char buffer[256];
	std::snprintf(buffer, sizeof(buffer), "%s", input);

	Evaluate eval;
	int64_t result = eval.Eval(buffer);
	if (eval.GetErr() != EvalError::NoError) {
		// One message per EvalError value, in enum order (see
		// src/core/hexcalc.h); index 0 ("no error") is never shown.
		static const char* errors[] = {
			"no error", "parentheses don't match", "invalid character",
			"division by zero"
		};
		char* errorPosition = eval.GetErrPos();
		// Format into a separate buffer, not buffer itself:
		// errorPosition points into buffer, and overlapping
		// snprintf source/destination is undefined behaviour
		// (it garbled this message in practice).
		char message[256];
		std::snprintf(message, sizeof(message), "  Error: %s at %s",
			errors[static_cast<int>(eval.GetErr())], errorPosition ? errorPosition : "");
		wgui_text_edit_set_text(app.output, message);
		return;
	}

	// Show the result at the selected width, with plain "\n" line endings.
	// The formatting itself is shared with the Windows front end
	// (see src/core/outputformat.cpp).
	char outputText[1024];
	formatResult(result, selectedBitWidth(app), "\n", outputText, sizeof(outputText));
	wgui_text_edit_set_text(app.output, outputText);
}

void draw(cairo_t* cairoContext, int width, int height, void* userData) {
	CalculatorApp& app = *static_cast<CalculatorApp*>(userData);

	cairo_set_source_rgb(cairoContext, 1, 1, 1);
	cairo_paint(cairoContext);

	// If the compositor draws our window frame (server-side
	// decoration, e.g. KWin), content starts at the very top;
	// otherwise wlgui draws its own title bar and the content
	// starts below it.
	bool serverDecorated = wgui_window_server_decorated(app.window);
	int contentTop = serverDecorated ? 0 : WGUI_TITLE_BAR_HEIGHT;

	wgui_ui_begin(app.ui, cairoContext, width, height);
	if (!serverDecorated) {
		wgui_rect titleRect = { 0, 0, width, WGUI_TITLE_BAR_HEIGHT };
		wgui_title_bar(app.ui, app.window, titleRect, "WinHexCalc " WINHEXCALC_VERSION " - https://www.github.com/azlan/WinHexCalc");
	}

	// Layout, in pixels: input at the top, the dropdown at the
	// bottom-left, the checkbox at the bottom-right, and the
	// output filling what is left. The wgui widgets return true
	// when the user changed them, which is when we refresh.
	wgui_rect inputRect = { 10, contentTop + 10, width - 20, 30 };
	if (wgui_text_input(app.ui, inputRect, app.input))
		updateOutput(app);

	wgui_rect bitWidthDropdownRect = { 10, height - 40, 100, 30 };
	if (wgui_dropdown(app.ui, bitWidthDropdownRect, kBitWidthLabels, 3,
		app.bitWidthDropdown))
		updateOutput(app);

	wgui_rect outputRect = { 10, contentTop + 50, width - 20, height - contentTop - 100 };
	wgui_text_view(app.ui, outputRect, app.output);

	wgui_rect alwaysOnTopRect = { width - 170, height - 40, 160, 30 };
	if (wgui_checkbox(app.ui, alwaysOnTopRect, "Always on Top", &app.alwaysOnTop))
		wgui_window_set_always_on_top(app.window, app.alwaysOnTop);

	wgui_ui_end(app.ui);
}

} // namespace

int main() {
	CalculatorApp app;

	wgui_window_options options;
	wgui_window_options_init(&options);
	options.title = "WinHexCalc " WINHEXCALC_VERSION " - https://www.github.com/azlan/WinHexCalc";
	options.width = kWindowWidth;
	options.height = kWindowHeight;
	// Escape hatch: wlgui adds a keycode offset by default because
	// some compositors send raw evdev keycodes. If yours already
	// sends standard keycodes, set WINHEXCALC_KEYCODE_OFFSET=0.
	if (const char* keycodeOffsetOverride = std::getenv("WINHEXCALC_KEYCODE_OFFSET")) {
		int parsedOffset = std::atoi(keycodeOffsetOverride);
		if (parsedOffset >= 0 && parsedOffset <= 8)
			options.keycode_offset = parsedOffset;
	}

	app.window = wgui_window_create(&options);
	if (!app.window) {
		std::fprintf(stderr, "%s\n", wgui_last_error());
		return 1;
	}

	app.input = wgui_text_edit_create();
	app.output = wgui_text_edit_create();
	app.bitWidthDropdown = wgui_combo_create(2);
	wgui_text_edit_set_max_length(app.input, kMaxInputLength);
	wgui_text_edit_set_read_only(app.output, true);
	app.ui = wgui_ui_create(app.window);
	// Start with keyboard focus in the input box.
	wgui_ui_focus(app.ui, app.input);

	wgui_callbacks callbacks = {};
	callbacks.draw = draw;
	wgui_window_set_callbacks(app.window, &callbacks, &app);
	wgui_window_request_redraw(app.window);

	int exitCode = wgui_window_run(app.window);

	wgui_ui_destroy(app.ui);
	wgui_combo_destroy(app.bitWidthDropdown);
	wgui_text_edit_destroy(app.input);
	wgui_text_edit_destroy(app.output);
	wgui_window_destroy(app.window);
	return exitCode;
}
