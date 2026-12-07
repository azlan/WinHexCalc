// wlgui - seat, keyboard, pointer and clipboard input.

#include "internal.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>

#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>

using namespace wlgui;

namespace {

// Symbols come from the compositor keymap via libxkbcommon, so layout,
// shift level and caps lock all work; this table is only a fallback.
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

void initXkb(wgui_window* window, const std::string& keymap) {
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

	if (window->xkbState)
		xkb_state_unref(window->xkbState);
	if (window->xkbKeymap)
		xkb_keymap_unref(window->xkbKeymap);
	if (window->xkbContext)
		xkb_context_unref(window->xkbContext);
	window->xkbContext = context;
	window->xkbKeymap = compiled;
	window->xkbState = state;
}

unsigned int resolveKeycode(const wgui_window* window, unsigned int keycode) {
	if (!window->xkbState || window->keycodeOffset == 0)
		return keycode;
	unsigned int shifted =
		keycode + static_cast<unsigned int>(window->keycodeOffset);
	return shifted <= xkb_keymap_max_keycode(window->xkbKeymap)
		? shifted : keycode;
}

bool modActive(xkb_state* state, const char* name) {
	return state &&
		xkb_state_mod_name_is_active(state, name,
			XKB_STATE_MODS_EFFECTIVE) > 0;
}

wgui_key mapKey(xkb_keysym_t sym, const std::string& text) {
	switch (sym) {
	case XKB_KEY_BackSpace: return WGUI_KEY_BACKSPACE;
	case XKB_KEY_Delete: return WGUI_KEY_DELETE;
	case XKB_KEY_Left: return WGUI_KEY_LEFT;
	case XKB_KEY_Right: return WGUI_KEY_RIGHT;
	case XKB_KEY_Home: return WGUI_KEY_HOME;
	case XKB_KEY_End: return WGUI_KEY_END;
	case XKB_KEY_Escape: return WGUI_KEY_ESCAPE;
	case XKB_KEY_Return:
	case XKB_KEY_KP_Enter: return WGUI_KEY_ENTER;
	case XKB_KEY_Tab: return WGUI_KEY_TAB;
	default: break;
	}
	if (!text.empty()) {
		unsigned char first = static_cast<unsigned char>(text[0]);
		if (first >= 0x20 && first != 0x7f)
			return WGUI_KEY_TEXT;
	}
	return WGUI_KEY_OTHER;
}

void dispatchKey(wgui_window* window, wgui_key key, const std::string& text,
	bool pressed, uint32_t serial) {
	wgui_key_event event = {};
	event.key = key;
	event.text = nullptr;
	event.pressed = pressed;
	event.ctrl = window->ctrl;
	event.shift = window->shift;
	event.alt = window->alt;
	event.super = window->super;
	event.serial = serial;
	queueKey(window, event, text);
}

// --- clipboard ---------------------------------------------------------

void dataSourceTarget(void*, wl_data_source*, const char*) {
}

void dataSourceSend(void* data, wl_data_source*, const char*, int32_t fd) {
	wgui_window* window = static_cast<wgui_window*>(data);
	size_t offset = 0;
	while (offset < window->clipboardText.size()) {
		ssize_t n = write(fd, window->clipboardText.data() + offset,
			window->clipboardText.size() - offset);
		if (n <= 0)
			break;
		offset += static_cast<size_t>(n);
	}
	close(fd);
}

void dataSourceCancelled(void* data, wl_data_source*) {
	wgui_window* window = static_cast<wgui_window*>(data);
	if (window->clipboardSource) {
		wl_data_source_destroy(window->clipboardSource);
		window->clipboardSource = nullptr;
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

void dataOfferOffer(void* data, wl_data_offer* offer, const char* mimeType) {
	wgui_window* window = static_cast<wgui_window*>(data);
	if (mimeType) {
		window->offerMimeTypes[offer].push_back(mimeType);
		if (offer == window->selectionOffer)
			window->selectionMimeTypes.push_back(mimeType);
	}
}

void dataOfferSourceActions(void*, wl_data_offer*, unsigned int) {
}

void dataOfferAction(void*, wl_data_offer*, unsigned int) {
}

wl_data_offer_listener dataOfferListener = {
	dataOfferOffer, dataOfferSourceActions, dataOfferAction
};

void dataDeviceOffer(void* data, wl_data_device*, wl_data_offer* offer) {
	wgui_window* window = static_cast<wgui_window*>(data);
	if (window->pendingOffer && window->pendingOffer != offer) {
		window->offerMimeTypes.erase(window->pendingOffer);
		wl_data_offer_destroy(window->pendingOffer);
	}
	window->pendingOffer = offer;
	if (offer) {
		window->offerMimeTypes[offer].clear();
		wl_data_offer_add_listener(offer, &dataOfferListener, window);
	}
}

void dataDeviceEnter(void* data, wl_data_device*, unsigned int, wl_surface*,
	wl_fixed_t, wl_fixed_t, wl_data_offer* offer) {
	wgui_window* window = static_cast<wgui_window*>(data);
	// Drag and drop is not supported; ignore the drag offer.
	if (offer && offer != window->selectionOffer) {
		if (window->pendingOffer == offer) {
			window->pendingOffer = nullptr;
			window->offerMimeTypes.erase(offer);
		}
		wl_data_offer_destroy(offer);
	}
}

void dataDeviceLeave(void*, wl_data_device*) {
}

void dataDeviceMotion(void*, wl_data_device*, unsigned int, wl_fixed_t,
	wl_fixed_t) {
}

void dataDeviceDrop(void*, wl_data_device*) {
}

void dataDeviceSelection(void* data, wl_data_device*, wl_data_offer* offer) {
	wgui_window* window = static_cast<wgui_window*>(data);
	if (window->pendingOffer && window->pendingOffer != offer) {
		window->offerMimeTypes.erase(window->pendingOffer);
		wl_data_offer_destroy(window->pendingOffer);
		window->pendingOffer = nullptr;
	}
	if (window->selectionOffer && window->selectionOffer != offer) {
		window->offerMimeTypes.erase(window->selectionOffer);
		wl_data_offer_destroy(window->selectionOffer);
		window->selectionOffer = nullptr;
		window->selectionMimeTypes.clear();
	}
	if (offer) {
		window->selectionOffer = offer;
		window->selectionMimeTypes = window->offerMimeTypes[offer];
		window->pendingOffer = nullptr;
	} else {
		window->selectionMimeTypes.clear();
	}
}

wl_data_device_listener dataDeviceListener = {
	dataDeviceOffer, dataDeviceEnter, dataDeviceLeave,
	dataDeviceMotion, dataDeviceDrop, dataDeviceSelection
};

// --- keyboard ----------------------------------------------------------

void keyboardKeymap(void* data, wl_keyboard*, unsigned int format, int fd,
	unsigned int size) {
	wgui_window* window = static_cast<wgui_window*>(data);
	if (format != XKB_KEYMAP_FORMAT_TEXT_V1 || size == 0 ||
		size > 1024 * 1024) {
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
	initXkb(window, keymap);
}

void keyboardEnter(void*, wl_keyboard*, unsigned int, wl_surface*, wl_array*) {
}

void keyboardLeave(void*, wl_keyboard*, unsigned int, wl_surface*) {
}

void keyboardKey(void* data, wl_keyboard*, unsigned int serial,
	unsigned int, unsigned int keycode, unsigned int state) {
	wgui_window* window = static_cast<wgui_window*>(data);
	window->lastSerial = serial;
	bool down = state == WL_KEYBOARD_KEY_STATE_PRESSED ||
		state == WL_KEYBOARD_KEY_STATE_REPEATED;

	unsigned int kc = resolveKeycode(window, keycode);
	if (window->xkbState)
		xkb_state_update_key(window->xkbState, kc,
			down ? XKB_KEY_DOWN : XKB_KEY_UP);
	if (!down)
		return;

	if (window->xkbState) {
		xkb_keysym_t sym = xkb_state_key_get_one_sym(window->xkbState, kc);
		char utf8[8] = {};
		int n = xkb_state_key_get_utf8(window->xkbState, kc, utf8,
			sizeof(utf8) - 1);
		std::string text = n > 0 ? std::string(utf8, static_cast<size_t>(n))
			: std::string();
		window->shift = modActive(window->xkbState, XKB_MOD_NAME_SHIFT);
		window->ctrl = modActive(window->xkbState, XKB_MOD_NAME_CTRL);
		window->alt = modActive(window->xkbState, XKB_MOD_NAME_ALT);
		window->super = modActive(window->xkbState, XKB_MOD_NAME_LOGO);
		dispatchKey(window, mapKey(sym, text), text, true, serial);
		return;
	}

	// Fallback when the keymap could not be compiled: US layout, evdev + 8.
	unsigned int code = keycode > 8 ? keycode - 8 : keycode;
	if (code == 42 || code == 54) {
		window->shift = true;
		return;
	}
	wgui_key key = WGUI_KEY_OTHER;
	std::string text;
	switch (code) {
	case 1: key = WGUI_KEY_ESCAPE; break;
	case 14: key = WGUI_KEY_BACKSPACE; break;
	case 15: key = WGUI_KEY_TAB; break;
	case 28: key = WGUI_KEY_ENTER; break;
	case 102: key = WGUI_KEY_HOME; break;
	case 105: key = WGUI_KEY_LEFT; break;
	case 106: key = WGUI_KEY_RIGHT; break;
	case 107: key = WGUI_KEY_END; break;
	case 111: key = WGUI_KEY_DELETE; break;
	default: {
		char c = keyToChar(code, window->shift);
		if (c) {
			key = WGUI_KEY_TEXT;
			text.assign(1, c);
		}
		break;
	}
	}
	dispatchKey(window, key, text, true, serial);
}

void keyboardModifiers(void* data, wl_keyboard*, unsigned int,
	unsigned int depressed, unsigned int latched, unsigned int locked,
	unsigned int) {
	wgui_window* window = static_cast<wgui_window*>(data);
	if (window->xkbState) {
		xkb_state_update_mask(window->xkbState, depressed, latched, locked,
			0, 0, 0);
		window->shift = modActive(window->xkbState, XKB_MOD_NAME_SHIFT);
		window->ctrl = modActive(window->xkbState, XKB_MOD_NAME_CTRL);
		window->alt = modActive(window->xkbState, XKB_MOD_NAME_ALT);
		window->super = modActive(window->xkbState, XKB_MOD_NAME_LOGO);
	} else {
		// XKB modifier indices: 0 = Shift, 1 = Lock, 2 = Control.
		window->shift = (depressed & 1u) != 0;
		window->ctrl = (depressed & 4u) != 0;
	}
}

void keyboardRepeatInfo(void*, wl_keyboard*, int, int) {
}

wl_keyboard_listener keyboardListener = {
	keyboardKeymap, keyboardEnter, keyboardLeave, keyboardKey,
	keyboardModifiers, keyboardRepeatInfo
};

// --- pointer -----------------------------------------------------------

wgui_mouse_button mapButton(unsigned int button) {
	switch (button) {
	case 0x110: return WGUI_MOUSE_LEFT;
	case 0x111: return WGUI_MOUSE_RIGHT;
	case 0x112: return WGUI_MOUSE_MIDDLE;
	default: return WGUI_MOUSE_OTHER;
	}
}

void pointerEnter(void* data, wl_pointer*, unsigned int, wl_surface*,
	wl_fixed_t x, wl_fixed_t y) {
	wgui_window* window = static_cast<wgui_window*>(data);
	window->pointerX = wl_fixed_to_int(x);
	window->pointerY = wl_fixed_to_int(y);
}

void pointerLeave(void*, wl_pointer*, unsigned int, wl_surface*) {
}

void pointerMotion(void* data, wl_pointer*, unsigned int, wl_fixed_t x,
	wl_fixed_t y) {
	wgui_window* window = static_cast<wgui_window*>(data);
	window->pointerX = wl_fixed_to_int(x);
	window->pointerY = wl_fixed_to_int(y);
	queuePointerMotion(window, window->pointerX, window->pointerY);
}

void pointerButton(void* data, wl_pointer*, unsigned int serial,
	unsigned int, unsigned int button, unsigned int state) {
	wgui_window* window = static_cast<wgui_window*>(data);
	window->lastSerial = serial;
	wgui_pointer_event event = {};
	event.x = window->pointerX;
	event.y = window->pointerY;
	event.button = mapButton(button);
	event.pressed = state == WL_POINTER_BUTTON_STATE_PRESSED;
	event.serial = serial;
	queuePointerButton(window, event);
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

void pointerAxisRelativeDirection(void*, wl_pointer*, unsigned int,
	unsigned int) {
}

void pointerWarp(void*, wl_pointer*, wl_fixed_t, wl_fixed_t) {
}

wl_pointer_listener pointerListener = {
	pointerEnter, pointerLeave, pointerMotion, pointerButton, pointerAxis,
	pointerFrame, pointerAxisSource, pointerAxisStop, pointerAxisDiscrete,
	pointerAxisValue120, pointerAxisRelativeDirection, pointerWarp
};

// --- seat --------------------------------------------------------------

void seatCapabilities(void* data, wl_seat* seat, unsigned int capabilities) {
	wgui_window* window = static_cast<wgui_window*>(data);
	if (window->dataManager && !window->dataDevice) {
		window->dataDevice =
			wl_data_device_manager_get_data_device(window->dataManager, seat);
		wl_data_device_add_listener(window->dataDevice, &dataDeviceListener,
			window);
	}
	if ((capabilities & WL_SEAT_CAPABILITY_KEYBOARD) && !window->keyboard) {
		window->keyboard = wl_seat_get_keyboard(seat);
		wl_keyboard_add_listener(window->keyboard, &keyboardListener, window);
	}
	if ((capabilities & WL_SEAT_CAPABILITY_POINTER) && !window->pointer) {
		window->pointer = wl_seat_get_pointer(seat);
		wl_pointer_add_listener(window->pointer, &pointerListener, window);
	}
}

void seatName(void*, wl_seat*, const char*) {
}

wl_seat_listener seatListener = { seatCapabilities, seatName };

} // namespace

namespace wlgui {

void initSeat(wgui_window* window) {
	wl_seat_add_listener(window->seat, &seatListener, window);
}

void queueKey(wgui_window* window, const wgui_key_event& event,
	const std::string& text) {
	if (window->ui && window->callbacks.draw) {
		wgui_ui_event queued;
		queued.type = wgui_ui_event::Key;
		queued.key = event;
		queued.key.text = nullptr;
		queued.text = text;
		window->ui->events.push_back(std::move(queued));
		requestRedraw(window);
	} else if (window->callbacks.key) {
		wgui_key_event copy = event;
		copy.text = text.c_str();
		window->callbacks.key(&copy, window->userdata);
	}
}

void queuePointerMotion(wgui_window* window, int x, int y) {
	wgui_pointer_event event = {};
	event.x = x;
	event.y = y;
	event.button = WGUI_MOUSE_OTHER;
	event.pressed = false;
	if (window->ui && window->callbacks.draw) {
		wgui_ui_event queued;
		queued.type = wgui_ui_event::Motion;
		queued.pointer = event;
		window->ui->events.push_back(std::move(queued));
		requestRedraw(window);
	} else if (window->callbacks.pointer_motion) {
		window->callbacks.pointer_motion(&event, window->userdata);
	}
}

void queuePointerButton(wgui_window* window,
	const wgui_pointer_event& event) {
	if (window->ui && window->callbacks.draw) {
		wgui_ui_event queued;
		queued.type = wgui_ui_event::Button;
		queued.pointer = event;
		window->ui->events.push_back(std::move(queued));
		requestRedraw(window);
	} else if (window->callbacks.pointer_button) {
		window->callbacks.pointer_button(&event, window->userdata);
	}
}

bool setClipboard(wgui_window* window, const std::string& text) {
	if (!window->dataDevice || !window->dataManager ||
		window->lastSerial == 0)
		return false;

	window->clipboardText = text;
	if (window->clipboardSource) {
		wl_data_source_destroy(window->clipboardSource);
		window->clipboardSource = nullptr;
	}
	window->clipboardSource =
		wl_data_device_manager_create_data_source(window->dataManager);
	wl_data_source_add_listener(window->clipboardSource, &dataSourceListener,
		window);
	wl_data_source_offer(window->clipboardSource, "UTF8_STRING");
	wl_data_source_offer(window->clipboardSource,
		"text/plain;charset=utf-8");
	wl_data_device_set_selection(window->dataDevice,
		window->clipboardSource, window->lastSerial);
	return true;
}

bool requestPaste(wgui_window* window, wgui_paste_fn callback,
	void* userdata) {
	if (!window->selectionOffer || !callback)
		return false;

	std::string mime;
	static const char* preferred[] = {
		"text/plain;charset=utf-8", "UTF8_STRING", "text/plain"
	};
	for (const char* candidate : preferred) {
		for (const std::string& available : window->selectionMimeTypes) {
			if (available == candidate) {
				mime = available;
				break;
			}
		}
		if (!mime.empty())
			break;
	}
	if (mime.empty()) {
		for (const std::string& available : window->selectionMimeTypes) {
			if (available.compare(0, 5, "text/") == 0) {
				mime = available;
				break;
			}
		}
	}
	if (mime.empty())
		return false;

	int fds[2];
	if (pipe(fds) != 0)
		return false;
	int flags = fcntl(fds[0], F_GETFL, 0);
	if (flags >= 0)
		fcntl(fds[0], F_SETFL, flags | O_NONBLOCK);

	wl_data_offer_receive(window->selectionOffer, mime.c_str(), fds[1]);
	close(fds[1]);

	if (window->pasteFd >= 0)
		close(window->pasteFd);
	window->pasteFd = fds[0];
	window->pasteCallback = callback;
	window->pasteUserdata = userdata;
	window->pasteBuffer.clear();
	return true;
}

} // namespace wlgui
