// WinHexCalc - Wayland UI built on the wlgui widget library.

#include <cairo.h>
#include "wlgui/wlgui.h"

#include "hexcalc.h"

#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

const int kWindowWidth = 630;
const int kWindowHeight = 400;
const int kMaxInput = 200;

struct App {
	wgui_window* window = nullptr;
	wgui_ui* ui = nullptr;
	wgui_text_edit* input = nullptr;
	wgui_text_edit* output = nullptr;
	bool alwaysOnTop = false;
};

void binaryString(unsigned int value, char out[36]) {
	int i = 0;
	for (int bit = 31; bit >= 0; --bit) {
		if (bit != 31 && (31 - bit) % 8 == 0)
			out[i++] = '-';
		out[i++] = ((value >> bit) & 1) ? '1' : '0';
	}
	out[i] = '\0';
}

void updateOutput(App& app) {
	const char* input = wgui_text_edit_get_text(app.input);
	if (!input || !*input) {
		wgui_text_edit_set_text(app.output, "");
		return;
	}

	char expr[256];
	std::snprintf(expr, sizeof(expr), "%s", input);

	Evaluate eval;
	int64_t result = eval.Eval(expr);
	if (eval.GetErr() != EEE_NO_ERROR) {
		static const char* errors[] = {
			"no error", "parentheses don't match", "invalid character",
			"division by zero"
		};
		char* pos = eval.GetErrPos();
		std::snprintf(expr, sizeof(expr), "  Error: %s at %s",
			errors[eval.GetErr()], pos ? pos : "");
		wgui_text_edit_set_text(app.output, expr);
		return;
	}

	char binaryHigh[36];
	char binaryLow[36];
	binaryString(static_cast<unsigned int>(result >> 32), binaryHigh);
	binaryString(static_cast<unsigned int>(result & 0xffffffffull), binaryLow);

	char text[9] = {};
	std::memcpy(text, &result, 8);
	for (int i = 0; i < 8; ++i) {
		unsigned char c = static_cast<unsigned char>(text[i]);
		if (!std::isprint(c))
			text[i] = '.';
	}

	char lines[1024];
	std::snprintf(lines, sizeof(lines),
		" Signed  : %lld\n"
		"\n"
		" Unsigned: %llu\n"
		"\n"
		" Hex     : 0x%016llX\n"
		"\n"
		" Binary  : %s\n"
		"           %s\n"
		"\n"
		" String  : %s",
		static_cast<long long>(result),
		static_cast<unsigned long long>(result),
		static_cast<unsigned long long>(result),
		binaryHigh, binaryLow, text);
	wgui_text_edit_set_text(app.output, lines);
}

void draw(cairo_t* cr, int width, int height, void* userdata) {
	App& app = *static_cast<App*>(userdata);

	cairo_set_source_rgb(cr, 1, 1, 1);
	cairo_paint(cr);

	bool serverDecorated = wgui_window_server_decorated(app.window);
	int top = serverDecorated ? 0 : WGUI_TITLE_BAR_HEIGHT;

	wgui_ui_begin(app.ui, cr, width, height);
	if (!serverDecorated) {
		wgui_rect title = { 0, 0, width, WGUI_TITLE_BAR_HEIGHT };
		wgui_title_bar(app.ui, app.window, title, "WinHexCalc (Wayland)");
	}

	wgui_rect input = { 10, top + 10, width - 20, 30 };
	if (wgui_text_input(app.ui, input, app.input))
		updateOutput(app);

	wgui_rect output = { 10, top + 50, width - 20, height - top - 100 };
	wgui_text_view(app.ui, output, app.output);

	wgui_rect checkbox = { width - 170, height - 40, 160, 30 };
	if (wgui_checkbox(app.ui, checkbox, "Always on Top", &app.alwaysOnTop))
		wgui_window_set_always_on_top(app.window, app.alwaysOnTop);

	wgui_ui_end(app.ui);
}

} // namespace

int main() {
	App app;

	wgui_window_options options;
	wgui_window_options_init(&options);
	options.title = "WinHexCalc (Wayland)";
	options.width = kWindowWidth;
	options.height = kWindowHeight;
	if (const char* override = std::getenv("WINHEXCALC_KEYCODE_OFFSET")) {
		int value = std::atoi(override);
		if (value >= 0 && value <= 8)
			options.keycode_offset = value;
	}

	app.window = wgui_window_create(&options);
	if (!app.window) {
		std::fprintf(stderr, "%s\n", wgui_last_error());
		return 1;
	}

	app.input = wgui_text_edit_create();
	app.output = wgui_text_edit_create();
	wgui_text_edit_set_max_length(app.input, kMaxInput);
	wgui_text_edit_set_read_only(app.output, true);
	app.ui = wgui_ui_create(app.window);
	wgui_ui_focus(app.ui, app.input);

	wgui_callbacks callbacks = {};
	callbacks.draw = draw;
	wgui_window_set_callbacks(app.window, &callbacks, &app);
	wgui_window_request_redraw(app.window);

	int result = wgui_window_run(app.window);

	wgui_ui_destroy(app.ui);
	wgui_text_edit_destroy(app.input);
	wgui_text_edit_destroy(app.output);
	wgui_window_destroy(app.window);
	return result;
}
