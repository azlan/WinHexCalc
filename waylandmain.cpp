// WinHexCalc - alternative Linux UI using Wayland.
// Wayland has no widgets, so the controls are drawn by hand into a shared-memory
// buffer with Cairo and driven by wl_keyboard / wl_pointer events.

#include <wayland-client.h>
#include "xdg-shell-protocol.h"
#include "xdg-decoration-protocol.h"
#include "plasma-window-management-protocol.h"

#include <cairo.h>
#include <xkbcommon/xkbcommon.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <string>

#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>

#include "hexcalc.h"

namespace {

const int kWindowWidth = 630;
const int kWindowHeight = 400;
const int kMaxInput = 200;
const unsigned int kPlasmaStateKeepAbove = 0x10;
const int kOutputTextX = 16;
const int kOutputFirstBaseline = 70;
const int kOutputRowHeight = 20;
const int kOutputFontSize = 14;
const int kTitleBarHeight = 36;
const int kTitleButtonWidth = 40;

// Symbols come from the compositor keymap via libxkbcommon, so layout,
// shift level and caps lock all work; the table below is only a fallback.
const unsigned int kXkbKeyBackSpace = XKB_KEY_BackSpace;

struct Output {
	wl_output* output = nullptr;
	int scale = 1;
};

struct Buffer {
	wl_buffer* buffer = nullptr;
	void* data = nullptr;
	size_t size = 0;
	int fd = -1;
	bool busy = false;
};

struct App {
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
	wl_data_offer* currentOffer = nullptr;
	wl_data_source* clipboardSource = nullptr;
	std::string clipboardText;
	uint32_t lastSerial = 0;

	int width = kWindowWidth;
	int height = kWindowHeight;
	int scale = 1;
	wl_output* currentOutput = nullptr;
	std::deque<Output> outputs;
	bool running = true;
	bool shift = false;
	bool alwaysOnTop = false;
	bool serverDecorated = false;
	bool maximized = false;
	int pointerX = 0;
	int pointerY = 0;
	std::string input;
	size_t cursor = 0; // byte offset into input, always on a UTF-8 boundary
	std::string output;
	size_t selectStart = 0;
	size_t selectEnd = 0;
	bool selecting = false;
	bool contextMenu = false;
	int menuX = 0;
	int menuY = 0;
	bool ctrl = false;
	// deque keeps element addresses stable for wl_buffer user data.
	std::deque<Buffer> buffers;

	xkb_context* xkbContext = nullptr;
	xkb_keymap* xkbKeymap = nullptr;
	xkb_state* xkbState = nullptr;
	// KWin here sends raw evdev codes; the keymap wants evdev + 8.
	// Override with WINHEXCALC_KEYCODE_OFFSET=0 on conforming compositors.
	int keycodeOffset = 8;
};

int contentTop(const App& app) {
	return app.serverDecorated ? 0 : kTitleBarHeight;
}

int contentHeight(const App& app) {
	return app.height - contentTop(app);
}

extern wl_buffer_listener bufferListener;

void initXkb(App& app, const std::string& keymap) {
	xkb_context* context = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
	xkb_keymap* compiled = context
		? xkb_keymap_new_from_string(context, keymap.c_str(),
			XKB_KEYMAP_FORMAT_TEXT_V1, XKB_KEYMAP_COMPILE_NO_FLAGS)
		: nullptr;
	xkb_state* state = compiled ? xkb_state_new(compiled) : nullptr;
	if (!state) {
		if (compiled)
			xkb_keymap_unref(compiled);
		if (context)
			xkb_context_unref(context);
		return;
	}

	app.xkbContext = context;
	app.xkbKeymap = compiled;
	app.xkbState = state;
}

// KWin here forwards raw evdev keycodes; the keymap (and the Wayland spec)
// uses evdev + 8. Apply that conversion before asking xkbcommon for symbols.
unsigned int resolveKeycode(const App& app, unsigned int keycode) {
	if (!app.xkbState || app.keycodeOffset == 0)
		return keycode;
	unsigned int shifted = keycode + static_cast<unsigned int>(app.keycodeOffset);
	return shifted <= xkb_keymap_max_keycode(app.xkbKeymap) ? shifted : keycode;
}

// Fallback for keymaps that cannot be compiled: US layout, evdev keycodes + 8.
char keyToChar(unsigned int code, bool shift) {
	switch (code) {
	case 2:  return shift ? '!' : '1';
	case 3:  return shift ? '@' : '2';
	case 4:  return shift ? '#' : '3';
	case 5:  return shift ? '$' : '4';
	case 6:  return shift ? '%' : '5';
	case 7:  return shift ? '^' : '6';
	case 8:  return shift ? '&' : '7';
	case 9:  return shift ? '*' : '8';
	case 10: return shift ? '(' : '9';
	case 11: return shift ? ')' : '0';
	case 12: return shift ? '_' : '-';
	case 13: return shift ? '+' : '=';
	case 16: return shift ? 'Q' : 'q';
	case 17: return shift ? 'W' : 'w';
	case 18: return shift ? 'E' : 'e';
	case 19: return shift ? 'R' : 'r';
	case 20: return shift ? 'T' : 't';
	case 21: return shift ? 'Y' : 'y';
	case 22: return shift ? 'U' : 'u';
	case 23: return shift ? 'I' : 'i';
	case 24: return shift ? 'O' : 'o';
	case 25: return shift ? 'P' : 'p';
	case 26: return shift ? '{' : '[';
	case 27: return shift ? '}' : ']';
	case 30: return shift ? 'A' : 'a';
	case 31: return shift ? 'S' : 's';
	case 32: return shift ? 'D' : 'd';
	case 33: return shift ? 'F' : 'f';
	case 34: return shift ? 'G' : 'g';
	case 35: return shift ? 'H' : 'h';
	case 36: return shift ? 'J' : 'j';
	case 37: return shift ? 'K' : 'k';
	case 38: return shift ? 'L' : 'l';
	case 39: return shift ? ':' : ';';
	case 40: return shift ? '"' : '\'';
	case 41: return shift ? '~' : '`';
	case 43: return shift ? '|' : '\\';
	case 44: return shift ? 'Z' : 'z';
	case 45: return shift ? 'X' : 'x';
	case 46: return shift ? 'C' : 'c';
	case 47: return shift ? 'V' : 'v';
	case 48: return shift ? 'B' : 'b';
	case 49: return shift ? 'N' : 'n';
	case 50: return shift ? 'M' : 'm';
	case 51: return shift ? '<' : ',';
	case 52: return shift ? '>' : '.';
	case 53: return shift ? '?' : '/';
	case 57: return ' ';
	}
	return 0;
}

bool isUtf8Continuation(unsigned char c) {
	return (c & 0xc0) == 0x80;
}

size_t previousCodepoint(const std::string& text, size_t pos) {
	if (pos == 0)
		return 0;
	--pos;
	while (pos > 0 && isUtf8Continuation(static_cast<unsigned char>(text[pos])))
		--pos;
	return pos;
}

size_t nextCodepoint(const std::string& text, size_t pos) {
	if (pos >= text.size())
		return text.size();
	++pos;
	while (pos < text.size() && isUtf8Continuation(static_cast<unsigned char>(text[pos])))
		++pos;
	return pos;
}

void setFont(cairo_t* cr) {
	cairo_select_font_face(cr, "monospace", CAIRO_FONT_SLANT_NORMAL,
		CAIRO_FONT_WEIGHT_NORMAL);
	cairo_set_font_size(cr, kOutputFontSize);
}

// Map a surface-local point in the output box to a byte offset in app.output.
size_t outputIndexAt(const App& app, int x, int y) {
	// Glyphs sit above the baseline; row 0 occupies roughly y = 56..70.
	int row = (y - contentTop(app) - (kOutputFirstBaseline - kOutputFontSize)) /
		kOutputRowHeight;
	if (row < 0)
		row = 0;

	size_t lineStart = 0;
	for (int i = 0; i < row; ++i) {
		size_t nl = app.output.find('\n', lineStart);
		if (nl == std::string::npos)
			return app.output.size();
		lineStart = nl + 1;
	}
	size_t lineEnd = app.output.find('\n', lineStart);
	if (lineEnd == std::string::npos)
		lineEnd = app.output.size();
	std::string line = app.output.substr(lineStart, lineEnd - lineStart);

	cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 1, 1);
	cairo_t* cr = cairo_create(surface);
	setFont(cr);
	double target = x - kOutputTextX;
	size_t best = lineStart;
	double bestDistance = target < 0 ? -target : target;
	for (size_t i = 0; i <= line.size(); ++i) {
		std::string prefix = line.substr(0, i);
		cairo_text_extents_t extents;
		cairo_text_extents(cr, prefix.c_str(), &extents);
		double distance = extents.x_advance > target
			? extents.x_advance - target : target - extents.x_advance;
		if (distance < bestDistance) {
			bestDistance = distance;
			best = lineStart + i;
		}
	}
	cairo_destroy(cr);
	cairo_surface_destroy(surface);
	return best;
}

bool inOutputBox(const App& app, int x, int y) {
	return x >= 10 && x < app.width - 10 &&
		y >= contentTop(app) + 50 && y < app.height - 50;
}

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
	if (app.input.empty()) {
		app.output.clear();
		return;
	}

	char expr[256];
	std::snprintf(expr, sizeof(expr), "%s", app.input.c_str());

	Evaluate eval;
	int64_t result = eval.Eval(expr);
	if (eval.GetErr() != EEE_NO_ERROR) {
		static const char* errors[] = {
			"no error", "parentheses don't match", "invalid character", "division by zero"
		};
		char* pos = eval.GetErrPos();
		std::snprintf(expr, sizeof(expr), "  Error: %s at %s",
			errors[eval.GetErr()], pos ? pos : "");
		app.output = expr;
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
	app.output = lines;
}

Buffer* acquireBuffer(App& app) {
	int pixelWidth = app.width * app.scale;
	int pixelHeight = app.height * app.scale;
	size_t size = static_cast<size_t>(pixelWidth) * pixelHeight * 4;
	for (Buffer& buffer : app.buffers) {
		if (!buffer.busy && buffer.size == size)
			return &buffer;
	}

	char path[] = "/tmp/waylandcalc-XXXXXX";
	int fd = mkstemp(path);
	if (fd < 0) {
		std::perror("mkstemp");
		return nullptr;
	}
	unlink(path);
	if (ftruncate(fd, static_cast<off_t>(size)) != 0) {
		std::perror("ftruncate");
		close(fd);
		return nullptr;
	}

	void* data = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	if (data == MAP_FAILED) {
		std::perror("mmap");
		close(fd);
		return nullptr;
	}

	wl_shm_pool* pool = wl_shm_create_pool(app.shm, fd, static_cast<int32_t>(size));
	wl_buffer* buffer = wl_shm_pool_create_buffer(pool, 0, pixelWidth, pixelHeight,
		pixelWidth * 4, WL_SHM_FORMAT_ARGB8888);
	wl_shm_pool_destroy(pool);

	app.buffers.push_back({ buffer, data, size, fd, false });
	Buffer* result = &app.buffers.back();
	wl_buffer_add_listener(buffer, &bufferListener, result);
	return result;
}

void releaseBuffer(void* data, wl_buffer*) {
	Buffer& buffer = *static_cast<Buffer*>(data);
	buffer.busy = false;
}

wl_buffer_listener bufferListener = { releaseBuffer };

void drawTitleBar(const App& app, cairo_t* cr) {
	cairo_set_source_rgb(cr, 0.16, 0.16, 0.18);
	cairo_rectangle(cr, 0, 0, app.width, kTitleBarHeight);
	cairo_fill(cr);

	setFont(cr);
	cairo_set_font_size(cr, 13);
	cairo_set_source_rgb(cr, 1, 1, 1);
	const char* title = "WinHexCalc (Wayland)";
	cairo_text_extents_t extents;
	cairo_text_extents(cr, title, &extents);
	cairo_move_to(cr, (app.width - extents.width) / 2 - extents.x_bearing, 23);
	cairo_show_text(cr, title);

	int closeX = app.width - kTitleButtonWidth;
	int maxX = closeX - kTitleButtonWidth;
	int minX = maxX - kTitleButtonWidth;
	cairo_set_line_width(cr, 1.2);
	cairo_move_to(cr, minX + 12, 18);
	cairo_line_to(cr, minX + 28, 18);
	cairo_stroke(cr);
	if (app.maximized) {
		cairo_rectangle(cr, maxX + 12, 14, 12, 12);
		cairo_rectangle(cr, maxX + 16, 11, 12, 12);
	} else {
		cairo_rectangle(cr, maxX + 12, 13, 16, 12);
	}
	cairo_stroke(cr);
	cairo_move_to(cr, closeX + 13, 13);
	cairo_line_to(cr, closeX + 27, 27);
	cairo_move_to(cr, closeX + 27, 13);
	cairo_line_to(cr, closeX + 13, 27);
	cairo_stroke(cr);
	cairo_set_font_size(cr, kOutputFontSize);
}

void drawFrame(App& app, Buffer& target) {
	int pixelWidth = app.width * app.scale;
	int pixelHeight = app.height * app.scale;
	cairo_surface_t* surface = cairo_image_surface_create_for_data(
		static_cast<unsigned char*>(target.data), CAIRO_FORMAT_ARGB32,
		pixelWidth, pixelHeight, pixelWidth * 4);
	cairo_t* cr = cairo_create(surface);
	cairo_scale(cr, app.scale, app.scale);

	cairo_set_source_rgb(cr, 1, 1, 1);
	cairo_paint(cr);
	if (!app.serverDecorated)
		drawTitleBar(app, cr);
	cairo_translate(cr, 0, contentTop(app));
	setFont(cr);
	cairo_set_source_rgb(cr, 0, 0, 0);
	cairo_set_line_width(cr, 1);

	// Input edit box.
	cairo_rectangle(cr, 10.5, 10.5, app.width - 20.0, 29.0);
	cairo_stroke(cr);
	cairo_move_to(cr, 16, 30);
	cairo_show_text(cr, app.input.c_str());
	std::string beforeCursor = app.input.substr(0, app.cursor);
	cairo_text_extents_t extents;
	cairo_text_extents(cr, beforeCursor.c_str(), &extents);
	cairo_move_to(cr, 16 + extents.x_advance, 15);
	cairo_line_to(cr, 16 + extents.x_advance, 35);
	cairo_stroke(cr);

	// Multiline output box.
	cairo_rectangle(cr, 10.5, 50.5, app.width - 20.0, contentHeight(app) - 100.0);
	cairo_stroke(cr);
	cairo_save(cr);
	cairo_rectangle(cr, 12, 52, app.width - 24, contentHeight(app) - 104);
	cairo_clip(cr);
	size_t selectedFrom = std::min(app.selectStart, app.selectEnd);
	size_t selectedTo = std::max(app.selectStart, app.selectEnd);
	const char* line = app.output.c_str();
	int row = 0;
	while (*line && row < 40) {
		const char* next = std::strchr(line, '\n');
		std::string text = next ? std::string(line, next - line) : std::string(line);
		size_t lineStart = static_cast<size_t>(line - app.output.c_str());
		size_t lineEnd = lineStart + text.size();
		if (selectedFrom < selectedTo && lineStart < selectedTo && selectedFrom < lineEnd) {
			size_t from = std::max(lineStart, selectedFrom);
			size_t to = std::min(lineEnd, selectedTo);
			cairo_text_extents_t prefixExtents;
			cairo_text_extents_t selectedExtents;
			cairo_text_extents(cr, app.output.substr(lineStart, from - lineStart).c_str(),
				&prefixExtents);
			cairo_text_extents(cr, app.output.substr(from, to - from).c_str(),
				&selectedExtents);
			cairo_set_source_rgb(cr, 0.72, 0.85, 1.0);
			cairo_rectangle(cr, kOutputTextX + prefixExtents.x_advance,
				kOutputFirstBaseline + row * kOutputRowHeight - kOutputFontSize,
				selectedExtents.x_advance, kOutputRowHeight - 2);
			cairo_fill(cr);
			cairo_set_source_rgb(cr, 0, 0, 0);
		}
		cairo_move_to(cr, kOutputTextX, kOutputFirstBaseline + row * kOutputRowHeight);
		cairo_show_text(cr, text.c_str());
		++row;
		if (!next)
			break;
		line = next + 1;
	}
	cairo_restore(cr);

	// "Always on Top" checkbox (visual state; see note in main()).
	int boxX = app.width - 170;
	int boxY = contentHeight(app) - 40;
	cairo_rectangle(cr, boxX + 0.5, boxY + 8.5, 15, 15);
	cairo_stroke(cr);
	if (app.alwaysOnTop) {
		cairo_move_to(cr, boxX + 3, boxY + 16);
		cairo_line_to(cr, boxX + 7, boxY + 20);
		cairo_line_to(cr, boxX + 14, boxY + 11);
		cairo_stroke(cr);
	}
	cairo_move_to(cr, boxX + 22, boxY + 21);
	cairo_show_text(cr, "Always on Top");

	if (app.contextMenu) {
		cairo_rectangle(cr, app.menuX + 0.5, app.menuY + 0.5, 100, 28);
		cairo_set_source_rgb(cr, 1, 1, 1);
		cairo_fill_preserve(cr);
		cairo_set_source_rgb(cr, 0, 0, 0);
		cairo_stroke(cr);
		cairo_move_to(cr, app.menuX + 10, app.menuY + 19);
		cairo_show_text(cr, "Copy");
	}

	cairo_surface_flush(surface);
	cairo_destroy(cr);
	cairo_surface_destroy(surface);
}

void redraw(App& app) {
	if (!app.surface || !app.shm)
		return;
	Buffer* buffer = acquireBuffer(app);
	if (!buffer)
		return;

	drawFrame(app, *buffer);
	wl_surface_set_buffer_scale(app.surface, app.scale);
	wl_surface_attach(app.surface, buffer->buffer, 0, 0);
	wl_surface_damage(app.surface, 0, 0, app.width, app.height);
	wl_surface_commit(app.surface);
	buffer->busy = true;
}

void outputGeometry(void*, wl_output*, int, int, int, int, int,
	const char*, const char*, int) {
}

void outputMode(void*, wl_output*, unsigned int, int, int, int) {
}

void outputDone(void*, wl_output*) {
}

void outputScale(void* data, wl_output* output, int factor) {
	App& app = *static_cast<App*>(data);
	for (Output& entry : app.outputs) {
		if (entry.output == output)
			entry.scale = factor;
	}

	int chosen = 1;
	if (app.currentOutput) {
		for (const Output& entry : app.outputs) {
			if (entry.output == app.currentOutput)
				chosen = entry.scale;
		}
	} else {
		for (const Output& entry : app.outputs)
			chosen = std::max(chosen, entry.scale);
	}
	if (chosen > 0 && app.scale != chosen) {
		app.scale = chosen;
		redraw(app);
	}
}

void outputName(void*, wl_output*, const char*) {
}

void outputDescription(void*, wl_output*, const char*) {
}

wl_output_listener outputListener = {
	outputGeometry, outputMode, outputDone, outputScale, outputName, outputDescription
};

void surfaceEnter(void* data, wl_surface*, wl_output* output) {
	App& app = *static_cast<App*>(data);
	app.currentOutput = output;
	for (const Output& entry : app.outputs) {
		if (entry.output == output && entry.scale > 0 && app.scale != entry.scale) {
			app.scale = entry.scale;
			redraw(app);
		}
	}
}

void surfaceLeave(void* data, wl_surface*, wl_output*) {
	static_cast<App*>(data)->currentOutput = nullptr;
}

void surfacePreferredScale(void* data, wl_surface*, int factor) {
	App& app = *static_cast<App*>(data);
	if (factor > 0 && app.scale != factor) {
		app.scale = factor;
		redraw(app);
	}
}

void surfacePreferredTransform(void*, wl_surface*, unsigned int) {
}

wl_surface_listener surfaceListener = {
	surfaceEnter, surfaceLeave, surfacePreferredScale, surfacePreferredTransform
};

enum class TitleHit { None, Move, Minimize, Maximize, Close };

TitleHit titleHit(const App& app, int x, int y) {
	if (app.serverDecorated || y < 0 || y >= kTitleBarHeight ||
		x < 0 || x >= app.width)
		return TitleHit::None;
	int closeX = app.width - kTitleButtonWidth;
	int maxX = closeX - kTitleButtonWidth;
	int minX = maxX - kTitleButtonWidth;
	if (x >= closeX)
		return TitleHit::Close;
	if (x >= maxX)
		return TitleHit::Maximize;
	if (x >= minX)
		return TitleHit::Minimize;
	return TitleHit::Move;
}

bool inCheckbox(const App& app, int x, int y) {
	int boxX = app.width - 170;
	int boxY = contentHeight(app) - 40;
	return x >= boxX && x < boxX + 160 && y >= boxY && y < boxY + 30;
}

// KWin keeps xdg_toplevel stacking decisions to itself; its Plasma window
// management protocol exposes the "keep above" state for our own window.
void applyAlwaysOnTop(App& app) {
	if (!app.plasmaWindow)
		return;
	org_kde_plasma_window_set_state(app.plasmaWindow, kPlasmaStateKeepAbove,
		app.alwaysOnTop ? kPlasmaStateKeepAbove : 0);
}

void dataSourceTarget(void*, wl_data_source*, const char*) {
}

void dataSourceSend(void* data, wl_data_source*, const char*, int32_t fd) {
	App& app = *static_cast<App*>(data);
	size_t offset = 0;
	while (offset < app.clipboardText.size()) {
		ssize_t n = write(fd, app.clipboardText.data() + offset,
			app.clipboardText.size() - offset);
		if (n <= 0)
			break;
		offset += static_cast<size_t>(n);
	}
	close(fd);
}

void dataSourceCancelled(void* data, wl_data_source*) {
	App& app = *static_cast<App*>(data);
	if (app.clipboardSource) {
		wl_data_source_destroy(app.clipboardSource);
		app.clipboardSource = nullptr;
	}
}

void dataSourceDndDone(void*, wl_data_source*) {
}

void dataSourceAction(void*, wl_data_source*, unsigned int) {
}

wl_data_source_listener dataSourceListener = {
	dataSourceTarget, dataSourceSend, dataSourceCancelled,
	dataSourceDndDone, dataSourceDndDone, dataSourceAction
};

void dataDeviceOffer(void* data, wl_data_device*, wl_data_offer* offer) {
	App& app = *static_cast<App*>(data);
	if (app.currentOffer)
		wl_data_offer_destroy(app.currentOffer);
	app.currentOffer = offer;
}

void dataDeviceEnter(void*, wl_data_device*, unsigned int, wl_surface*,
	wl_fixed_t, wl_fixed_t, wl_data_offer*) {
}

void dataDeviceLeave(void*, wl_data_device*) {
}

void dataDeviceMotion(void*, wl_data_device*, unsigned int, wl_fixed_t, wl_fixed_t) {
}

void dataDeviceDrop(void*, wl_data_device*) {
}

void dataDeviceSelection(void*, wl_data_device*, wl_data_offer*) {
}

wl_data_device_listener dataDeviceListener = {
	dataDeviceOffer, dataDeviceEnter, dataDeviceLeave,
	dataDeviceMotion, dataDeviceDrop, dataDeviceSelection
};

void copySelection(App& app) {
	size_t from = std::min(app.selectStart, app.selectEnd);
	size_t to = std::max(app.selectStart, app.selectEnd);
	if (from == to || !app.dataDevice || !app.dataManager)
		return;

	app.clipboardText = app.output.substr(from, to - from);
	if (app.clipboardSource) {
		wl_data_source_destroy(app.clipboardSource);
		app.clipboardSource = nullptr;
	}
	app.clipboardSource = wl_data_device_manager_create_data_source(app.dataManager);
	wl_data_source_add_listener(app.clipboardSource, &dataSourceListener, &app);
	wl_data_source_offer(app.clipboardSource, "UTF8_STRING");
	wl_data_source_offer(app.clipboardSource, "text/plain;charset=utf-8");
	wl_data_device_set_selection(app.dataDevice, app.clipboardSource, app.lastSerial);
}

void registryGlobal(void* data, wl_registry* registry, unsigned int name,
	const char* interface, unsigned int version) {
	App& app = *static_cast<App*>(data);
	if (std::strcmp(interface, "wl_compositor") == 0) {
		app.compositor = static_cast<wl_compositor*>(wl_registry_bind(registry, name,
			&wl_compositor_interface, version > 5 ? 5 : version));
	} else if (std::strcmp(interface, "wl_shm") == 0) {
		app.shm = static_cast<wl_shm*>(wl_registry_bind(registry, name,
			&wl_shm_interface, version > 1 ? 1 : version));
	} else if (std::strcmp(interface, "wl_seat") == 0 && !app.seat) {
		app.seat = static_cast<wl_seat*>(wl_registry_bind(registry, name,
			&wl_seat_interface, version > 7 ? 7 : version));
	} else if (std::strcmp(interface, "xdg_wm_base") == 0) {
		app.wmBase = static_cast<xdg_wm_base*>(wl_registry_bind(registry, name,
			&xdg_wm_base_interface, version > 3 ? 3 : version));
	} else if (std::strcmp(interface, "zxdg_decoration_manager_v1") == 0) {
		app.decorationManager = static_cast<zxdg_decoration_manager_v1*>(wl_registry_bind(
			registry, name, &zxdg_decoration_manager_v1_interface,
			version > 2 ? 2 : version));
	} else if (std::strcmp(interface, "org_kde_plasma_window_management") == 0) {
		app.plasmaManager = static_cast<org_kde_plasma_window_management*>(wl_registry_bind(
			registry, name, &org_kde_plasma_window_management_interface,
			version > 21 ? 21 : version));
	} else if (std::strcmp(interface, "wl_data_device_manager") == 0) {
		app.dataManager = static_cast<wl_data_device_manager*>(wl_registry_bind(
			registry, name, &wl_data_device_manager_interface,
			version > 3 ? 3 : version));
	} else if (std::strcmp(interface, "wl_output") == 0) {
		wl_output* output = static_cast<wl_output*>(wl_registry_bind(
			registry, name, &wl_output_interface, version > 4 ? 4 : version));
		app.outputs.push_back({ output, 1 });
		wl_output_add_listener(output, &outputListener, &app);
	}
}

void registryGlobalRemove(void*, wl_registry*, unsigned int) {
}

wl_registry_listener registryListener = { registryGlobal, registryGlobalRemove };

void plasmaShowDesktopChanged(void*, org_kde_plasma_window_management*, unsigned int) {
}

void plasmaWindow(void*, org_kde_plasma_window_management*, unsigned int) {
}

void plasmaStackingOrder(void*, org_kde_plasma_window_management*, wl_array*) {
}

void plasmaStackingOrderUuid(void*, org_kde_plasma_window_management*, const char*) {
}

void plasmaWindowWithUuid(void* data, org_kde_plasma_window_management*,
	unsigned int, const char* uuid) {
	App& app = *static_cast<App*>(data);
	if (app.captureWindowUuid && uuid)
		app.lastWindowUuid = uuid;
}

void plasmaStackingOrder2(void*, org_kde_plasma_window_management*) {
}

org_kde_plasma_window_management_listener plasmaManagerListener = {
	plasmaShowDesktopChanged, plasmaWindow, plasmaStackingOrder,
	plasmaStackingOrderUuid, plasmaWindowWithUuid, plasmaStackingOrder2
};

extern wl_keyboard_listener keyboardListener;
extern wl_pointer_listener pointerListener;

void seatCapabilities(void* data, wl_seat* seat, unsigned int capabilities) {
	App& app = *static_cast<App*>(data);
	if (app.dataManager && !app.dataDevice) {
		app.dataDevice = wl_data_device_manager_get_data_device(app.dataManager, seat);
		wl_data_device_add_listener(app.dataDevice, &dataDeviceListener, &app);
	}
	if ((capabilities & WL_SEAT_CAPABILITY_KEYBOARD) && !app.keyboard) {
		app.keyboard = wl_seat_get_keyboard(seat);
		wl_keyboard_add_listener(app.keyboard, &keyboardListener, &app);
	}
	if ((capabilities & WL_SEAT_CAPABILITY_POINTER) && !app.pointer) {
		app.pointer = wl_seat_get_pointer(seat);
		wl_pointer_add_listener(app.pointer, &pointerListener, &app);
	}
}

void seatName(void*, wl_seat*, const char*) {
}

wl_seat_listener seatListener = { seatCapabilities, seatName };

void keyboardKeymap(void* data, wl_keyboard*, unsigned int format, int fd, unsigned int size) {
	App& app = *static_cast<App*>(data);
	if (format != XKB_KEYMAP_FORMAT_TEXT_V1 || size == 0 || size > 1024 * 1024) {
		close(fd);
		return;
	}

	// The compositor's keymap fd is a memfd: mmap it rather than read()
	// (read() can hit EOF immediately on some compositors).
	void* mapped = mmap(nullptr, size, PROT_READ, MAP_PRIVATE, fd, 0);
	close(fd);
	if (mapped == MAP_FAILED)
		return;

	std::string keymap(static_cast<const char*>(mapped), size);
	munmap(mapped, size);
	initXkb(app, keymap);
}

void keyboardEnter(void*, wl_keyboard*, unsigned int, wl_surface*, wl_array*) {
}

void keyboardLeave(void*, wl_keyboard*, unsigned int, wl_surface*) {
}

void keyboardKey(void* data, wl_keyboard*, unsigned int serial, unsigned int,
	unsigned int keycode, unsigned int state) {
	App& app = *static_cast<App*>(data);
	app.lastSerial = serial;
	bool down = state == WL_KEYBOARD_KEY_STATE_PRESSED ||
		state == WL_KEYBOARD_KEY_STATE_REPEATED;

	unsigned int kc = resolveKeycode(app, keycode);
	if (app.xkbState)
		xkb_state_update_key(app.xkbState, kc, down ? XKB_KEY_DOWN : XKB_KEY_UP);
	if (!down)
		return;

	if (app.xkbState) {
		xkb_keysym_t sym = xkb_state_key_get_one_sym(app.xkbState, kc);
		if (app.ctrl && (sym == 'c' || sym == 'C')) {
			copySelection(app);
			redraw(app);
			return;
		}
		if (sym == XKB_KEY_Escape && app.contextMenu) {
			app.contextMenu = false;
			redraw(app);
			return;
		}
		if (sym == kXkbKeyBackSpace) {
			if (app.cursor > 0) {
				size_t start = previousCodepoint(app.input, app.cursor);
				app.input.erase(start, app.cursor - start);
				app.cursor = start;
			}
		} else if (sym == XKB_KEY_Delete) {
			if (app.cursor < app.input.size()) {
				size_t end = nextCodepoint(app.input, app.cursor);
				app.input.erase(app.cursor, end - app.cursor);
			}
		} else if (sym == XKB_KEY_Left) {
			app.cursor = previousCodepoint(app.input, app.cursor);
		} else if (sym == XKB_KEY_Right) {
			app.cursor = nextCodepoint(app.input, app.cursor);
		} else if (sym == XKB_KEY_Home) {
			app.cursor = 0;
		} else if (sym == XKB_KEY_End) {
			app.cursor = app.input.size();
		} else if (sym < 0xff00) {
			char utf8[8] = {};
			int n = xkb_state_key_get_utf8(app.xkbState, kc, utf8, sizeof(utf8) - 1);
			unsigned char first = static_cast<unsigned char>(utf8[0]);
			if (n > 0 && first >= 0x20 && first != 0x7f &&
				app.input.size() + static_cast<size_t>(n) <= kMaxInput) {
				app.input.insert(app.cursor, utf8, static_cast<size_t>(n));
				app.cursor += static_cast<size_t>(n);
			}
		}
	} else {
		// Fallback when the keymap could not be compiled: US layout, evdev + 8.
		unsigned int code = keycode > 8 ? keycode - 8 : keycode;
		if (code == 42 || code == 54) {
			app.shift = true;
			return;
		}
		if (code == 14) { // Backspace
			if (app.cursor > 0) {
				size_t start = previousCodepoint(app.input, app.cursor);
				app.input.erase(start, app.cursor - start);
				app.cursor = start;
			}
		} else if (code == 111) { // Delete
			if (app.cursor < app.input.size()) {
				size_t end = nextCodepoint(app.input, app.cursor);
				app.input.erase(app.cursor, end - app.cursor);
			}
		} else if (code == 105) {
			app.cursor = previousCodepoint(app.input, app.cursor);
		} else if (code == 106) {
			app.cursor = nextCodepoint(app.input, app.cursor);
		} else if (code == 102) {
			app.cursor = 0;
		} else if (code == 107) {
			app.cursor = app.input.size();
		} else {
			char c = keyToChar(code, app.shift);
			if (c && app.input.size() < kMaxInput) {
				app.input.insert(app.cursor, 1, c);
				++app.cursor;
			}
		}
	}

	updateOutput(app);
	redraw(app);
}

void keyboardModifiers(void* data, wl_keyboard*, unsigned int,
	unsigned int depressed, unsigned int latched, unsigned int locked, unsigned int) {
	App& app = *static_cast<App*>(data);
	if (app.xkbState)
		xkb_state_update_mask(app.xkbState, depressed, latched, locked, 0, 0, 0);
	// XKB modifier indices: 0 = Shift, 1 = Lock, 2 = Control.
	app.shift = (depressed & 1u) != 0;
	app.ctrl = (depressed & 4u) != 0;
}

void keyboardRepeatInfo(void*, wl_keyboard*, int, int) {
}

wl_keyboard_listener keyboardListener = {
	keyboardKeymap, keyboardEnter, keyboardLeave, keyboardKey,
	keyboardModifiers, keyboardRepeatInfo
};

void pointerEnter(void* data, wl_pointer*, unsigned int, wl_surface*,
	wl_fixed_t x, wl_fixed_t y) {
	App& app = *static_cast<App*>(data);
	app.pointerX = wl_fixed_to_int(x);
	app.pointerY = wl_fixed_to_int(y);
}

void pointerLeave(void*, wl_pointer*, unsigned int, wl_surface*) {
}

void pointerMotion(void* data, wl_pointer*, unsigned int, wl_fixed_t x, wl_fixed_t y) {
	App& app = *static_cast<App*>(data);
	app.pointerX = wl_fixed_to_int(x);
	app.pointerY = wl_fixed_to_int(y);
	if (app.selecting) {
		app.selectEnd = outputIndexAt(app, app.pointerX, app.pointerY);
		redraw(app);
	}
}

void pointerButton(void* data, wl_pointer*, unsigned int serial, unsigned int,
	unsigned int button, unsigned int state) {
	App& app = *static_cast<App*>(data);
	app.lastSerial = serial;
	bool pressed = state == WL_POINTER_BUTTON_STATE_PRESSED;

	if (button == 0x110) { // left
		if (!pressed) {
			if (app.selecting) {
				app.selecting = false;
				redraw(app);
			}
			return;
		}
		TitleHit title = titleHit(app, app.pointerX, app.pointerY);
		if (title != TitleHit::None) {
			if (!pressed)
				return;
			switch (title) {
			case TitleHit::Move:
				xdg_toplevel_move(app.toplevel, app.seat, serial);
				break;
			case TitleHit::Minimize:
				xdg_toplevel_set_minimized(app.toplevel);
				break;
			case TitleHit::Maximize:
				if (app.maximized)
					xdg_toplevel_unset_maximized(app.toplevel);
				else
					xdg_toplevel_set_maximized(app.toplevel);
				break;
			case TitleHit::Close:
				app.running = false; // cleanup in main destroys the toplevel
				break;
			default:
				break;
			}
			return;
		}
		if (app.contextMenu) {
			bool inItem = app.pointerX >= app.menuX &&
				app.pointerX < app.menuX + 100 &&
				app.pointerY >= app.menuY && app.pointerY < app.menuY + 28;
			app.contextMenu = false;
			if (inItem)
				copySelection(app);
			redraw(app);
			return;
		}
		if (inCheckbox(app, app.pointerX, app.pointerY)) {
			app.alwaysOnTop = !app.alwaysOnTop;
			applyAlwaysOnTop(app);
			redraw(app);
			return;
		}
		if (inOutputBox(app, app.pointerX, app.pointerY)) {
			size_t pos = outputIndexAt(app, app.pointerX, app.pointerY);
			app.selectStart = app.selectEnd = pos;
			app.selecting = true;
			redraw(app);
		}
	} else if (button == 0x111 && pressed && // right (BTN_RIGHT)
		inOutputBox(app, app.pointerX, app.pointerY)) {
		app.menuX = std::max(10, std::min(app.pointerX, app.width - 110));
		app.menuY = std::max(50, std::min(app.pointerY, app.height - 80));
		app.contextMenu = true;
		redraw(app);
	}
}

void pointerAxis(void*, wl_pointer*, unsigned int, unsigned int, wl_fixed_t) {
}

void pointerFrame(void*, wl_pointer*) {
}

void pointerAxisSource(void*, wl_pointer*, unsigned int) {
}

void pointerAxisStop(void*, wl_pointer*, unsigned int, unsigned int) {
}

void pointerAxisDiscrete(void*, wl_pointer*, unsigned int, int) {
}

void pointerAxisValue120(void*, wl_pointer*, unsigned int, int) {
}

void pointerAxisRelativeDirection(void*, wl_pointer*, unsigned int, unsigned int) {
}

void pointerWarp(void*, wl_pointer*, wl_fixed_t, wl_fixed_t) {
}

wl_pointer_listener pointerListener = {
	pointerEnter, pointerLeave, pointerMotion, pointerButton, pointerAxis,
	pointerFrame, pointerAxisSource, pointerAxisStop, pointerAxisDiscrete,
	pointerAxisValue120, pointerAxisRelativeDirection, pointerWarp
};

void wmBasePing(void*, xdg_wm_base* base, unsigned int serial) {
	xdg_wm_base_pong(base, serial);
}

xdg_wm_base_listener wmBaseListener = { wmBasePing };

void decorationConfigure(void* data, zxdg_toplevel_decoration_v1*, unsigned int mode) {
	App& app = *static_cast<App*>(data);
	bool decorated = mode == ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE;
	if (app.serverDecorated != decorated) {
		app.serverDecorated = decorated;
		redraw(app);
	}
}

zxdg_toplevel_decoration_v1_listener decorationListener = { decorationConfigure };

void xdgSurfaceConfigure(void* data, xdg_surface* surface, unsigned int serial) {
	xdg_surface_ack_configure(surface, serial);
	App& app = *static_cast<App*>(data);
	updateOutput(app);
	redraw(app);
}

xdg_surface_listener xdgSurfaceListener = { xdgSurfaceConfigure };

void toplevelConfigure(void* data, xdg_toplevel*, int width, int height, wl_array* states) {
	App& app = *static_cast<App*>(data);
	if (width > 100 && height > 100) {
		app.width = width;
		app.height = height;
	}
	app.maximized = false;
	if (states) {
		const char* data = static_cast<const char*>(states->data);
		const unsigned int* state = reinterpret_cast<const unsigned int*>(data);
		const unsigned int* end = reinterpret_cast<const unsigned int*>(data + states->size);
		for (; state < end; ++state) {
			if (*state == XDG_TOPLEVEL_STATE_MAXIMIZED)
				app.maximized = true;
		}
	}
}

void toplevelClose(void* data, xdg_toplevel*) {
	static_cast<App*>(data)->running = false;
}

void toplevelConfigureBounds(void*, xdg_toplevel*, int, int) {
}

void toplevelWmCapabilities(void*, xdg_toplevel*, wl_array*) {
}

xdg_toplevel_listener toplevelListener = {
	toplevelConfigure, toplevelClose, toplevelConfigureBounds, toplevelWmCapabilities
};

} // namespace

int main() {
	App app;
	if (const char* override = std::getenv("WINHEXCALC_KEYCODE_OFFSET")) {
		int value = std::atoi(override);
		if (value >= 0 && value <= 8)
			app.keycodeOffset = value;
	}
	app.display = wl_display_connect(nullptr);
	if (!app.display) {
		std::fprintf(stderr, "Cannot connect to a Wayland compositor.\n");
		return 1;
	}

	app.registry = wl_display_get_registry(app.display);
	wl_registry_add_listener(app.registry, &registryListener, &app);
	wl_display_roundtrip(app.display);

	if (!app.compositor || !app.shm || !app.seat || !app.wmBase) {
		std::fprintf(stderr, "Missing wl_compositor, wl_shm, wl_seat or xdg_wm_base.\n");
		return 1;
	}

	wl_seat_add_listener(app.seat, &seatListener, &app);
	if (app.plasmaManager)
		org_kde_plasma_window_management_add_listener(app.plasmaManager,
			&plasmaManagerListener, &app);
	wl_display_roundtrip(app.display); // deliver seat capabilities and existing windows

	xdg_wm_base_add_listener(app.wmBase, &wmBaseListener, nullptr);

	app.surface = wl_compositor_create_surface(app.compositor);
	wl_surface_add_listener(app.surface, &surfaceListener, &app);
	app.xdgSurface = xdg_wm_base_get_xdg_surface(app.wmBase, app.surface);
	xdg_surface_add_listener(app.xdgSurface, &xdgSurfaceListener, &app);
	app.toplevel = xdg_surface_get_toplevel(app.xdgSurface);
	xdg_toplevel_add_listener(app.toplevel, &toplevelListener, &app);
	if (app.decorationManager) {
		app.decoration = zxdg_decoration_manager_v1_get_toplevel_decoration(
			app.decorationManager, app.toplevel);
		zxdg_toplevel_decoration_v1_add_listener(app.decoration,
			&decorationListener, &app);
		zxdg_toplevel_decoration_v1_set_mode(app.decoration,
			ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
	}
	xdg_toplevel_set_title(app.toplevel, "WinHexCalc (Wayland)");
	app.captureWindowUuid = true;
	wl_surface_commit(app.surface);
	wl_display_roundtrip(app.display);
	app.captureWindowUuid = false;
	if (app.plasmaManager && !app.lastWindowUuid.empty()) {
		app.plasmaWindow = org_kde_plasma_window_management_get_window_by_uuid(
			app.plasmaManager, app.lastWindowUuid.c_str());
	}

	updateOutput(app);
	redraw(app);

	// Wayland has no portable "keep above" request for xdg_toplevel; the
	// checkbox tracks the state but cannot change stacking order by itself.
	while (app.running && wl_display_dispatch(app.display) != -1) {
	}

	if (app.plasmaWindow)
		org_kde_plasma_window_destroy(app.plasmaWindow);
	if (app.plasmaManager)
		org_kde_plasma_window_management_destroy(app.plasmaManager);
	if (app.decoration)
		zxdg_toplevel_decoration_v1_destroy(app.decoration);
	if (app.decorationManager)
		zxdg_decoration_manager_v1_destroy(app.decorationManager);
	xdg_toplevel_destroy(app.toplevel);
	xdg_surface_destroy(app.xdgSurface);
	wl_surface_destroy(app.surface);
	if (app.keyboard)
		wl_keyboard_destroy(app.keyboard);
	if (app.pointer)
		wl_pointer_destroy(app.pointer);
	wl_seat_destroy(app.seat);
	for (Output& entry : app.outputs)
		wl_output_destroy(entry.output);
	wl_registry_destroy(app.registry);
	for (Buffer& buffer : app.buffers) {
		wl_buffer_destroy(buffer.buffer);
		munmap(buffer.data, buffer.size);
		close(buffer.fd);
	}
	if (app.currentOffer)
		wl_data_offer_destroy(app.currentOffer);
	if (app.clipboardSource)
		wl_data_source_destroy(app.clipboardSource);
	if (app.dataDevice)
		wl_data_device_destroy(app.dataDevice);
	if (app.dataManager)
		wl_data_device_manager_destroy(app.dataManager);
	if (app.xkbState)
		xkb_state_unref(app.xkbState);
	if (app.xkbKeymap)
		xkb_keymap_unref(app.xkbKeymap);
	if (app.xkbContext)
		xkb_context_unref(app.xkbContext);
	wl_display_disconnect(app.display);
	return 0;
}
