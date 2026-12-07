// wlgui - window, display, buffers and window management.

#include "internal.h"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>

#include <fcntl.h>
#include <poll.h>
#include <sys/mman.h>
#include <unistd.h>

using namespace wlgui;

namespace {

std::string g_lastError;

void bufferRelease(void* data, wl_buffer*) {
	wgui_buffer& buffer = *static_cast<wgui_buffer*>(data);
	buffer.busy = false;
}

wl_buffer_listener bufferListener = { bufferRelease };

void outputGeometry(void*, wl_output*, int, int, int, int, int,
	const char*, const char*, int) {
}

void outputMode(void*, wl_output*, unsigned int, int, int, int) {
}

void outputDone(void*, wl_output*) {
}

void outputScale(void* data, wl_output* output, int factor) {
	wgui_window* window = static_cast<wgui_window*>(data);
	for (wgui_output& entry : window->outputs) {
		if (entry.output == output)
			entry.scale = factor;
	}

	int chosen = 1;
	if (window->currentOutput) {
		for (const wgui_output& entry : window->outputs) {
			if (entry.output == window->currentOutput)
				chosen = entry.scale;
		}
	} else {
		for (const wgui_output& entry : window->outputs)
			chosen = std::max(chosen, entry.scale);
	}
	if (chosen > 0 && window->scale != chosen) {
		window->scale = chosen;
		requestRedraw(window);
	}
}

void outputName(void*, wl_output*, const char*) {
}

void outputDescription(void*, wl_output*, const char*) {
}

wl_output_listener outputListener = {
	outputGeometry, outputMode, outputDone, outputScale, outputName,
	outputDescription
};

void surfaceEnter(void* data, wl_surface*, wl_output* output) {
	wgui_window* window = static_cast<wgui_window*>(data);
	window->currentOutput = output;
	for (const wgui_output& entry : window->outputs) {
		if (entry.output == output && entry.scale > 0 &&
			window->scale != entry.scale) {
			window->scale = entry.scale;
			requestRedraw(window);
		}
	}
}

void surfaceLeave(void* data, wl_surface*, wl_output*) {
	static_cast<wgui_window*>(data)->currentOutput = nullptr;
}

void surfacePreferredScale(void* data, wl_surface*, int factor) {
	wgui_window* window = static_cast<wgui_window*>(data);
	if (factor > 0 && window->scale != factor) {
		window->scale = factor;
		requestRedraw(window);
	}
}

void surfacePreferredTransform(void*, wl_surface*, unsigned int) {
}

wl_surface_listener surfaceListener = {
	surfaceEnter, surfaceLeave, surfacePreferredScale, surfacePreferredTransform
};

void registryGlobal(void* data, wl_registry* registry, unsigned int name,
	const char* interface, unsigned int version) {
	wgui_window* window = static_cast<wgui_window*>(data);
	if (std::strcmp(interface, "wl_compositor") == 0) {
		window->compositor = static_cast<wl_compositor*>(wl_registry_bind(
			registry, name, &wl_compositor_interface, version > 5 ? 5 : version));
	} else if (std::strcmp(interface, "wl_shm") == 0) {
		window->shm = static_cast<wl_shm*>(wl_registry_bind(registry, name,
			&wl_shm_interface, version > 1 ? 1 : version));
	} else if (std::strcmp(interface, "wl_seat") == 0 && !window->seat) {
		window->seat = static_cast<wl_seat*>(wl_registry_bind(registry, name,
			&wl_seat_interface, version > 7 ? 7 : version));
	} else if (std::strcmp(interface, "xdg_wm_base") == 0) {
		window->wmBase = static_cast<xdg_wm_base*>(wl_registry_bind(registry, name,
			&xdg_wm_base_interface, version > 3 ? 3 : version));
	} else if (std::strcmp(interface, "zxdg_decoration_manager_v1") == 0) {
		window->decorationManager = static_cast<zxdg_decoration_manager_v1*>(
			wl_registry_bind(registry, name,
				&zxdg_decoration_manager_v1_interface,
				version > 2 ? 2 : version));
	} else if (std::strcmp(interface, "org_kde_plasma_window_management") == 0) {
		window->plasmaManager = static_cast<org_kde_plasma_window_management*>(
			wl_registry_bind(registry, name,
				&org_kde_plasma_window_management_interface,
				version > 21 ? 21 : version));
	} else if (std::strcmp(interface, "wl_data_device_manager") == 0) {
		window->dataManager = static_cast<wl_data_device_manager*>(
			wl_registry_bind(registry, name, &wl_data_device_manager_interface,
				version > 3 ? 3 : version));
	} else if (std::strcmp(interface, "wl_output") == 0) {
		wl_output* output = static_cast<wl_output*>(wl_registry_bind(
			registry, name, &wl_output_interface, version > 4 ? 4 : version));
		window->outputs.push_back({ output, 1 });
		wl_output_add_listener(output, &outputListener, window);
	}
}

void registryGlobalRemove(void*, wl_registry*, unsigned int) {
}

wl_registry_listener registryListener = {
	registryGlobal, registryGlobalRemove
};

void wmBasePing(void*, xdg_wm_base* base, unsigned int serial) {
	xdg_wm_base_pong(base, serial);
}

xdg_wm_base_listener wmBaseListener = { wmBasePing };

void decorationConfigure(void* data, zxdg_toplevel_decoration_v1*,
	unsigned int mode) {
	wgui_window* window = static_cast<wgui_window*>(data);
	bool decorated = mode == ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE;
	if (window->serverDecorated != decorated) {
		window->serverDecorated = decorated;
		requestRedraw(window);
	}
}

zxdg_toplevel_decoration_v1_listener decorationListener = {
	decorationConfigure
};

void xdgSurfaceConfigure(void* data, xdg_surface* surface, unsigned int serial) {
	xdg_surface_ack_configure(surface, serial);
	requestRedraw(static_cast<wgui_window*>(data));
}

xdg_surface_listener xdgSurfaceListener = { xdgSurfaceConfigure };

void toplevelConfigure(void* data, xdg_toplevel*, int width, int height,
	wl_array* states) {
	wgui_window* window = static_cast<wgui_window*>(data);
	if (width > 0 && height > 0) {
		window->width = width;
		window->height = height;
		if (window->callbacks.resize)
			window->callbacks.resize(width, height, window->userdata);
	}
	window->maximized = false;
	if (states) {
		const char* data = static_cast<const char*>(states->data);
		const unsigned int* state =
			reinterpret_cast<const unsigned int*>(data);
		const unsigned int* end =
			reinterpret_cast<const unsigned int*>(data + states->size);
		for (; state < end; ++state) {
			if (*state == XDG_TOPLEVEL_STATE_MAXIMIZED)
				window->maximized = true;
		}
	}
	requestRedraw(window);
}

void toplevelClose(void* data, xdg_toplevel*) {
	wgui_window* window = static_cast<wgui_window*>(data);
	window->running = false;
	if (window->callbacks.close)
		window->callbacks.close(window->userdata);
}

void toplevelConfigureBounds(void*, xdg_toplevel*, int, int) {
}

void toplevelWmCapabilities(void*, xdg_toplevel*, wl_array*) {
}

xdg_toplevel_listener toplevelListener = {
	toplevelConfigure, toplevelClose, toplevelConfigureBounds,
	toplevelWmCapabilities
};

void plasmaShowDesktopChanged(void*, org_kde_plasma_window_management*,
	unsigned int) {
}

void plasmaWindow(void*, org_kde_plasma_window_management*, unsigned int) {
}

void plasmaStackingOrder(void*, org_kde_plasma_window_management*, wl_array*) {
}

void plasmaStackingOrderUuid(void*, org_kde_plasma_window_management*,
	const char*) {
}

void plasmaWindowWithUuid(void* data, org_kde_plasma_window_management*,
	unsigned int, const char* uuid) {
	wgui_window* window = static_cast<wgui_window*>(data);
	if (window->captureWindowUuid && uuid)
		window->lastWindowUuid = uuid;
}

void plasmaStackingOrder2(void*, org_kde_plasma_window_management*) {
}

org_kde_plasma_window_management_listener plasmaManagerListener = {
	plasmaShowDesktopChanged, plasmaWindow, plasmaStackingOrder,
	plasmaStackingOrderUuid, plasmaWindowWithUuid, plasmaStackingOrder2
};

const unsigned int kPlasmaStateKeepAbove = 0x10;

void applyAlwaysOnTop(wgui_window* window) {
	if (!window->plasmaWindow)
		return;
	org_kde_plasma_window_set_state(window->plasmaWindow,
		kPlasmaStateKeepAbove,
		window->alwaysOnTop ? kPlasmaStateKeepAbove : 0);
}

wgui_buffer* acquireBuffer(wgui_window* window) {
	int pixelWidth = window->width * window->scale;
	int pixelHeight = window->height * window->scale;
	size_t size = static_cast<size_t>(pixelWidth) * pixelHeight * 4;
	for (wgui_buffer& buffer : window->buffers) {
		if (!buffer.busy && buffer.size == size)
			return &buffer;
	}

	char path[] = "/tmp/wlgui-XXXXXX";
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

	wl_shm_pool* pool = wl_shm_create_pool(window->shm, fd,
		static_cast<int32_t>(size));
	wl_buffer* buffer = wl_shm_pool_create_buffer(pool, 0, pixelWidth,
		pixelHeight, pixelWidth * 4, WL_SHM_FORMAT_ARGB8888);
	wl_shm_pool_destroy(pool);

	window->buffers.push_back({ buffer, data, size, fd, false });
	wgui_buffer* result = &window->buffers.back();
	wl_buffer_add_listener(buffer, &bufferListener, result);
	return result;
}

void readPaste(wgui_window* window) {
	if (window->pasteFd < 0)
		return;
	char chunk[4096];
	for (;;) {
		ssize_t n = read(window->pasteFd, chunk, sizeof(chunk));
		if (n > 0) {
			window->pasteBuffer.append(chunk, static_cast<size_t>(n));
			continue;
		}
		if (n == 0) {
			close(window->pasteFd);
			window->pasteFd = -1;
			wgui_paste_fn callback = window->pasteCallback;
			void* userdata = window->pasteUserdata;
			std::string text = window->pasteBuffer;
			window->pasteCallback = nullptr;
			window->pasteUserdata = nullptr;
			window->pasteBuffer.clear();
			if (callback)
				callback(text.c_str(), userdata);
			requestRedraw(window);
			return;
		}
		if (errno == EAGAIN || errno == EWOULDBLOCK)
			return;
		close(window->pasteFd);
		window->pasteFd = -1;
		window->pasteCallback = nullptr;
		window->pasteUserdata = nullptr;
		window->pasteBuffer.clear();
		return;
	}
}

void destroyContents(wgui_window* window) {
	if (window->pasteFd >= 0) {
		close(window->pasteFd);
		window->pasteFd = -1;
	}
	if (window->plasmaWindow)
		org_kde_plasma_window_destroy(window->plasmaWindow);
	if (window->plasmaManager)
		org_kde_plasma_window_management_destroy(window->plasmaManager);
	if (window->decoration)
		zxdg_toplevel_decoration_v1_destroy(window->decoration);
	if (window->decorationManager)
		zxdg_decoration_manager_v1_destroy(window->decorationManager);
	if (window->toplevel)
		xdg_toplevel_destroy(window->toplevel);
	if (window->xdgSurface)
		xdg_surface_destroy(window->xdgSurface);
	if (window->surface)
		wl_surface_destroy(window->surface);
	if (window->keyboard)
		wl_keyboard_destroy(window->keyboard);
	if (window->pointer)
		wl_pointer_destroy(window->pointer);
	if (window->pendingOffer)
		wl_data_offer_destroy(window->pendingOffer);
	if (window->selectionOffer)
		wl_data_offer_destroy(window->selectionOffer);
	window->offerMimeTypes.clear();
	if (window->clipboardSource)
		wl_data_source_destroy(window->clipboardSource);
	if (window->dataDevice)
		wl_data_device_destroy(window->dataDevice);
	if (window->dataManager)
		wl_data_device_manager_destroy(window->dataManager);
	if (window->seat)
		wl_seat_destroy(window->seat);
	for (wgui_output& entry : window->outputs)
		wl_output_destroy(entry.output);
	if (window->registry)
		wl_registry_destroy(window->registry);
	for (wgui_buffer& buffer : window->buffers) {
		if (buffer.buffer)
			wl_buffer_destroy(buffer.buffer);
		if (buffer.data && buffer.data != MAP_FAILED)
			munmap(buffer.data, buffer.size);
		if (buffer.fd >= 0)
			close(buffer.fd);
	}
	window->buffers.clear();
	if (window->xkbState)
		xkb_state_unref(window->xkbState);
	if (window->xkbKeymap)
		xkb_keymap_unref(window->xkbKeymap);
	if (window->xkbContext)
		xkb_context_unref(window->xkbContext);
	if (window->display)
		wl_display_disconnect(window->display);
	window->display = nullptr;
}

} // namespace

namespace wlgui {

void setError(const char* message) {
	g_lastError = message ? message : "";
}

void requestRedraw(wgui_window* window) {
	window->redrawPending = true;
}

void redraw(wgui_window* window) {
	if (!window->surface || !window->shm || !window->callbacks.draw)
		return;
	wgui_buffer* buffer = acquireBuffer(window);
	if (!buffer)
		return;

	int pixelWidth = window->width * window->scale;
	int pixelHeight = window->height * window->scale;
	cairo_surface_t* surface = cairo_image_surface_create_for_data(
		static_cast<unsigned char*>(buffer->data), CAIRO_FORMAT_ARGB32,
		pixelWidth, pixelHeight, pixelWidth * 4);
	cairo_t* cr = cairo_create(surface);
	cairo_scale(cr, window->scale, window->scale);
	window->callbacks.draw(cr, window->width, window->height,
		window->userdata);
	cairo_surface_flush(surface);
	cairo_destroy(cr);
	cairo_surface_destroy(surface);

	wl_surface_set_buffer_scale(window->surface, window->scale);
	wl_surface_attach(window->surface, buffer->buffer, 0, 0);
	wl_surface_damage(window->surface, 0, 0, window->width, window->height);
	wl_surface_commit(window->surface);
	buffer->busy = true;
	window->redrawPending = false;
}

} // namespace wlgui

extern "C" {

void wgui_window_options_init(wgui_window_options* options) {
	if (!options)
		return;
	std::memset(options, 0, sizeof(*options));
	options->title = "wlgui";
	options->width = 640;
	options->height = 480;
	options->request_server_decoration = true;
	options->keycode_offset = 8;
}

const char* wgui_last_error(void) {
	return g_lastError.c_str();
}

wgui_window* wgui_window_create(const wgui_window_options* options) {
	wgui_window_options defaults;
	wgui_window_options_init(&defaults);
	if (!options)
		options = &defaults;

	wgui_window* window = new wgui_window();
	window->width = options->width > 0 ? options->width : defaults.width;
	window->height = options->height > 0 ? options->height : defaults.height;
	window->keycodeOffset =
		options->keycode_offset >= 0 ? options->keycode_offset : 8;
	std::string title = options->title ? options->title : defaults.title;

	window->display = wl_display_connect(nullptr);
	if (!window->display) {
		setError("Cannot connect to a Wayland compositor.");
		delete window;
		return nullptr;
	}

	window->registry = wl_display_get_registry(window->display);
	wl_registry_add_listener(window->registry, &registryListener, window);
	wl_display_roundtrip(window->display);

	if (!window->compositor || !window->shm || !window->seat ||
		!window->wmBase) {
		setError("Missing wl_compositor, wl_shm, wl_seat or xdg_wm_base.");
		destroyContents(window);
		delete window;
		return nullptr;
	}

	initSeat(window);
	if (window->plasmaManager)
		org_kde_plasma_window_management_add_listener(window->plasmaManager,
			&plasmaManagerListener, window);
	wl_display_roundtrip(window->display);

	xdg_wm_base_add_listener(window->wmBase, &wmBaseListener, window);

	window->surface = wl_compositor_create_surface(window->compositor);
	wl_surface_add_listener(window->surface, &surfaceListener, window);
	window->xdgSurface = xdg_wm_base_get_xdg_surface(window->wmBase,
		window->surface);
	xdg_surface_add_listener(window->xdgSurface, &xdgSurfaceListener, window);
	window->toplevel = xdg_surface_get_toplevel(window->xdgSurface);
	xdg_toplevel_add_listener(window->toplevel, &toplevelListener, window);
	if (window->decorationManager && options->request_server_decoration) {
		window->decoration = zxdg_decoration_manager_v1_get_toplevel_decoration(
			window->decorationManager, window->toplevel);
		zxdg_toplevel_decoration_v1_add_listener(window->decoration,
			&decorationListener, window);
		zxdg_toplevel_decoration_v1_set_mode(window->decoration,
			ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
	}
	xdg_toplevel_set_title(window->toplevel, title.c_str());
	window->captureWindowUuid = true;
	wl_surface_commit(window->surface);
	wl_display_roundtrip(window->display);
	window->captureWindowUuid = false;
	if (window->plasmaManager && !window->lastWindowUuid.empty()) {
		window->plasmaWindow =
			org_kde_plasma_window_management_get_window_by_uuid(
				window->plasmaManager, window->lastWindowUuid.c_str());
	}

	requestRedraw(window);
	return window;
}

void wgui_window_destroy(wgui_window* window) {
	if (!window)
		return;
	destroyContents(window);
	delete window;
}

void wgui_window_set_callbacks(wgui_window* window,
	const wgui_callbacks* callbacks, void* userdata) {
	if (!window)
		return;
	if (callbacks)
		window->callbacks = *callbacks;
	else
		std::memset(&window->callbacks, 0, sizeof(window->callbacks));
	window->userdata = userdata;
}

int wgui_window_run(wgui_window* window) {
	if (!window)
		return 1;
	while (window->running) {
		if (!wgui_window_dispatch(window))
			return 1;
	}
	return 0;
}

bool wgui_window_dispatch(wgui_window* window) {
	if (!window || !window->display)
		return false;
	if (window->redrawPending)
		redraw(window);

	while (wl_display_prepare_read(window->display) != 0) {
		if (wl_display_dispatch_pending(window->display) < 0)
			return false;
	}
	if (wl_display_flush(window->display) < 0 && errno != EAGAIN) {
		wl_display_cancel_read(window->display);
		return false;
	}

	pollfd fds[2];
	fds[0].fd = wl_display_get_fd(window->display);
	fds[0].events = POLLIN;
	fds[0].revents = 0;
	int count = 1;
	if (window->pasteFd >= 0) {
		fds[1].fd = window->pasteFd;
		fds[1].events = POLLIN;
		fds[1].revents = 0;
		count = 2;
	}

	int ready = poll(fds, count, -1);
	if (ready < 0) {
		wl_display_cancel_read(window->display);
		return errno == EINTR;
	}

	if (fds[0].revents & POLLIN) {
		if (wl_display_read_events(window->display) < 0)
			return false;
		if (wl_display_dispatch_pending(window->display) < 0)
			return false;
	} else {
		wl_display_cancel_read(window->display);
		if (fds[0].revents & (POLLERR | POLLHUP))
			return false;
	}

	if (count > 1 && (fds[1].revents & (POLLIN | POLLHUP)))
		readPaste(window);

	return true;
}

void wgui_window_request_redraw(wgui_window* window) {
	if (window)
		requestRedraw(window);
}

void wgui_window_set_title(wgui_window* window, const char* title) {
	if (!window || !window->toplevel || !title)
		return;
	xdg_toplevel_set_title(window->toplevel, title);
}

void wgui_window_move(wgui_window* window, uint32_t serial) {
	if (window && window->toplevel && window->seat)
		xdg_toplevel_move(window->toplevel, window->seat, serial);
}

void wgui_window_minimize(wgui_window* window) {
	if (window && window->toplevel)
		xdg_toplevel_set_minimized(window->toplevel);
}

void wgui_window_toggle_maximize(wgui_window* window) {
	if (!window || !window->toplevel)
		return;
	if (window->maximized)
		xdg_toplevel_unset_maximized(window->toplevel);
	else
		xdg_toplevel_set_maximized(window->toplevel);
}

void wgui_window_close(wgui_window* window) {
	if (!window)
		return;
	window->running = false;
}

bool wgui_window_is_maximized(const wgui_window* window) {
	return window && window->maximized;
}

bool wgui_window_server_decorated(const wgui_window* window) {
	return window && window->serverDecorated;
}

int wgui_window_width(const wgui_window* window) {
	return window ? window->width : 0;
}

int wgui_window_height(const wgui_window* window) {
	return window ? window->height : 0;
}

int wgui_window_scale(const wgui_window* window) {
	return window ? window->scale : 1;
}

bool wgui_window_supports_always_on_top(const wgui_window* window) {
	return window && window->plasmaWindow;
}

void wgui_window_set_always_on_top(wgui_window* window, bool on) {
	if (!window)
		return;
	window->alwaysOnTop = on;
	applyAlwaysOnTop(window);
}

bool wgui_window_set_clipboard(wgui_window* window, const char* text) {
	return window && text && setClipboard(window, text);
}

bool wgui_window_request_paste(wgui_window* window,
	wgui_paste_fn callback, void* userdata) {
	return window && requestPaste(window, callback, userdata);
}

} // extern "C"
