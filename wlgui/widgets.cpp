// wlgui - immediate-mode widgets, text editing and popups.

#include "internal.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>

namespace {

const int kFontSize = 14;
const int kRowHeight = 20;
const int kPopupItemHeight = 28;

void setFont(cairo_t* cr) {
	cairo_select_font_face(cr, "monospace", CAIRO_FONT_SLANT_NORMAL,
		CAIRO_FONT_WEIGHT_NORMAL);
	cairo_set_font_size(cr, kFontSize);
}

double textAdvance(cairo_t* cr, const std::string& text) {
	if (text.empty())
		return 0;
	cairo_text_extents_t extents;
	cairo_text_extents(cr, text.c_str(), &extents);
	return extents.x_advance;
}

bool inside(wgui_rect rect, int x, int y) {
	return x >= rect.x && x < rect.x + rect.width &&
		y >= rect.y && y < rect.y + rect.height;
}

void drawEditFrame(cairo_t* cr, wgui_rect rect, bool focused) {
	if (focused) {
		cairo_set_source_rgb(cr, 0.20, 0.45, 0.85);
		cairo_set_line_width(cr, 2);
		cairo_rectangle(cr, rect.x + 1, rect.y + 1, rect.width - 2,
			rect.height - 2);
	} else {
		cairo_set_source_rgb(cr, 0, 0, 0);
		cairo_set_line_width(cr, 1);
		cairo_rectangle(cr, rect.x + 0.5, rect.y + 0.5, rect.width - 1,
			rect.height - 1);
	}
	cairo_stroke(cr);
	cairo_set_source_rgb(cr, 0, 0, 0);
	cairo_set_line_width(cr, 1);
}

bool isUtf8Continuation(unsigned char c) {
	return (c & 0xc0) == 0x80;
}

size_t indexAt(wgui_ui* ui, const std::string& text, int x, int y,
	wgui_rect rect, bool multiline) {
	setFont(ui->cr);
	size_t lineStart = 0;
	size_t lineEnd = text.size();
	if (multiline) {
		int row = (y - (rect.y + kRowHeight)) / kRowHeight;
		if (row < 0)
			row = 0;
		for (int i = 0; i < row; ++i) {
			size_t nl = text.find('\n', lineStart);
			if (nl == std::string::npos)
				return text.size();
			lineStart = nl + 1;
		}
		size_t nl = text.find('\n', lineStart);
		lineEnd = nl == std::string::npos ? text.size() : nl;
	}

	double target = x - (rect.x + 6);
	size_t best = lineStart;
	double bestDistance = target < 0 ? -target : target;
	for (size_t i = lineStart; i <= lineEnd; ++i) {
		double advance = textAdvance(ui->cr,
			text.substr(lineStart, i - lineStart));
		double distance = advance > target ? advance - target : target - advance;
		if (distance < bestDistance) {
			bestDistance = distance;
			best = i;
		}
	}
	return best;
}

void drawMultiline(cairo_t* cr, const std::string& text, wgui_rect rect,
	size_t selectedFrom, size_t selectedTo) {
	double textX = rect.x + 6;
	double baseline = rect.y + kRowHeight;
	size_t lineStart = 0;
	int row = 0;
	while (lineStart <= text.size()) {
		size_t nl = text.find('\n', lineStart);
		size_t lineEnd = nl == std::string::npos ? text.size() : nl;

		if (selectedFrom < selectedTo && lineStart < selectedTo &&
			selectedFrom < lineEnd) {
			size_t from = std::max(lineStart, selectedFrom);
			size_t to = std::min(lineEnd, selectedTo);
			double x1 = textAdvance(cr,
				text.substr(lineStart, from - lineStart));
			double x2 = textAdvance(cr,
				text.substr(lineStart, to - lineStart));
			cairo_set_source_rgb(cr, 0.72, 0.85, 1.0);
			cairo_rectangle(cr, textX + x1, baseline + row * kRowHeight -
				kFontSize, x2 - x1, kRowHeight - 2);
			cairo_fill(cr);
			cairo_set_source_rgb(cr, 0, 0, 0);
		}

		cairo_move_to(cr, textX, baseline + row * kRowHeight);
		cairo_show_text(cr, text.substr(lineStart, lineEnd - lineStart).c_str());
		++row;
		if (nl == std::string::npos)
			break;
		lineStart = nl + 1;
	}
}

void openPopup(wgui_ui* ui, int x, int y,
	std::vector<wgui_popup_item> items) {
	if (!ui || items.empty())
		return;
	setFont(ui->cr);
	int width = 120;
	for (const wgui_popup_item& item : items)
		width = std::max(width, static_cast<int>(textAdvance(ui->cr,
			item.label)) + 24);
	int height = static_cast<int>(items.size()) * kPopupItemHeight;
	ui->popupOpen = true;
	ui->popupX = std::max(0, std::min(x, ui->width - width));
	ui->popupY = std::max(0, std::min(y, ui->height - height));
	ui->popupWidth = width;
	ui->popupHeight = height;
	ui->popupHover = -1;
	ui->popupItems = std::move(items);
}

void closePopup(wgui_ui* ui) {
	ui->popupOpen = false;
	ui->popupHover = -1;
	ui->popupItems.clear();
}

int popupItemAt(const wgui_ui* ui, int x, int y) {
	if (!ui->popupOpen)
		return -1;
	if (x < ui->popupX || x >= ui->popupX + ui->popupWidth ||
		y < ui->popupY || y >= ui->popupY + ui->popupHeight)
		return -1;
	return (y - ui->popupY) / kPopupItemHeight;
}

void handlePopupEvents(wgui_ui* ui) {
	if (!ui->popupOpen)
		return;
	for (wgui_ui_event& event : ui->events) {
		if (event.consumed)
			continue;
		if (event.type == wgui_ui_event::Key) {
			if (event.key.key == WGUI_KEY_ESCAPE && event.key.pressed) {
				closePopup(ui);
				event.consumed = true;
			} else {
				closePopup(ui);
			}
		} else if (event.type == wgui_ui_event::Motion) {
			ui->popupHover = popupItemAt(ui, event.pointer.x, event.pointer.y);
			event.consumed = true;
		} else if (event.type == wgui_ui_event::Button) {
			if (event.pointer.button == WGUI_MOUSE_LEFT &&
				event.pointer.pressed) {
				int index = popupItemAt(ui, event.pointer.x, event.pointer.y);
				if (index >= 0) {
					std::function<void()> action = ui->popupItems[index].action;
					closePopup(ui);
					if (action)
						action();
				} else {
					closePopup(ui);
				}
				event.consumed = true;
			} else if (event.pointer.button == WGUI_MOUSE_RIGHT &&
				event.pointer.pressed) {
				closePopup(ui);
				event.consumed = true;
			} else {
				event.consumed = true;
			}
		}
	}
}

void drawPopup(wgui_ui* ui) {
	if (!ui->popupOpen)
		return;
	cairo_t* cr = ui->cr;
	setFont(cr);
	cairo_set_line_width(cr, 1);

	cairo_set_source_rgb(cr, 1, 1, 1);
	cairo_rectangle(cr, ui->popupX + 0.5, ui->popupY + 0.5,
		ui->popupWidth - 1, ui->popupHeight - 1);
	cairo_fill(cr);

	if (ui->popupHover >= 0) {
		cairo_set_source_rgb(cr, 0.86, 0.91, 0.98);
		cairo_rectangle(cr, ui->popupX + 1,
			ui->popupY + ui->popupHover * kPopupItemHeight + 1,
			ui->popupWidth - 2, kPopupItemHeight - 2);
		cairo_fill(cr);
	}

	cairo_set_source_rgb(cr, 0, 0, 0);
	for (size_t i = 1; i < ui->popupItems.size(); ++i) {
		double y = ui->popupY + static_cast<int>(i) * kPopupItemHeight + 0.5;
		cairo_move_to(cr, ui->popupX + 0.5, y);
		cairo_line_to(cr, ui->popupX + ui->popupWidth - 0.5, y);
		cairo_stroke(cr);
	}
	cairo_rectangle(cr, ui->popupX + 0.5, ui->popupY + 0.5,
		ui->popupWidth - 1, ui->popupHeight - 1);
	cairo_stroke(cr);

	for (size_t i = 0; i < ui->popupItems.size(); ++i) {
		int y = ui->popupY + static_cast<int>(i) * kPopupItemHeight;
		cairo_move_to(cr, ui->popupX + 10, y + kPopupItemHeight - 9);
		cairo_show_text(cr, ui->popupItems[i].label.c_str());
	}
}

} // namespace

namespace wlgui {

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
	while (pos < text.size() &&
		isUtf8Continuation(static_cast<unsigned char>(text[pos])))
		++pos;
	return pos;
}

void textSelection(const wgui_text_edit& edit, size_t* from, size_t* to) {
	*from = std::min(edit.anchor, edit.cursor);
	*to = std::max(edit.anchor, edit.cursor);
}

void deleteSelection(wgui_text_edit* edit) {
	size_t from;
	size_t to;
	textSelection(*edit, &from, &to);
	if (from == to)
		return;
	edit->text.erase(from, to - from);
	edit->cursor = from;
	edit->anchor = from;
	edit->dirty = true;
}

void insertText(wgui_text_edit* edit, const std::string& text) {
	if (edit->readOnly)
		return;
	std::string sanitized;
	for (char c : text) {
		if (!edit->multiline && (c == '\n' || c == '\r'))
			sanitized += ' ';
		else
			sanitized += c;
	}

	deleteSelection(edit);
	size_t from = edit->cursor;
	std::string added;
	for (size_t i = 0; i < sanitized.size();) {
		size_t next = nextCodepoint(sanitized, i);
		size_t length = next - i;
		if (edit->maxLength > 0 &&
			edit->text.size() + added.size() + length > edit->maxLength)
			break;
		added.append(sanitized, i, length);
		i = next;
	}
	edit->text.insert(from, added);
	edit->cursor = from + added.size();
	edit->anchor = edit->cursor;
	edit->dirty = true;
}

void copySelection(wgui_window* window, wgui_text_edit* edit) {
	size_t from;
	size_t to;
	textSelection(*edit, &from, &to);
	if (from == to)
		return;
	setClipboard(window, edit->text.substr(from, to - from));
}

void cutSelection(wgui_window* window, wgui_text_edit* edit) {
	if (edit->readOnly)
		return;
	size_t from;
	size_t to;
	textSelection(*edit, &from, &to);
	if (from == to)
		return;
	if (setClipboard(window, edit->text.substr(from, to - from)))
		deleteSelection(edit);
}

void pasteInto(wgui_window* window, wgui_text_edit* edit) {
	if (edit->readOnly)
		return;
	requestPaste(window, [](const char* text, void* userdata) {
		insertText(static_cast<wgui_text_edit*>(userdata), text);
	}, edit);
}

void selectAll(wgui_text_edit* edit) {
	edit->anchor = 0;
	edit->cursor = edit->text.size();
}

} // namespace wlgui

using namespace wlgui;

namespace {

void cycleFocus(wgui_ui* ui, bool backwards) {
	if (ui->textEdits.empty()) {
		ui->focused = nullptr;
		return;
	}
	size_t index = 0;
	for (size_t i = 0; i < ui->textEdits.size(); ++i) {
		if (ui->textEdits[i] == ui->focused) {
			index = i;
			break;
		}
	}
	if (backwards)
		index = (index + ui->textEdits.size() - 1) % ui->textEdits.size();
	else
		index = (index + 1) % ui->textEdits.size();
	ui->focused = ui->textEdits[index];
}

// Returns true when the text changed.
bool handleEditKey(wgui_ui* ui, wgui_text_edit* edit,
	const wgui_ui_event& event) {	const wgui_key_event& key = event.key;
	if (!key.pressed)
		return false;

	if (key.ctrl) {
		char shortcut = 0;
		if (!event.text.empty()) {
			unsigned char c = static_cast<unsigned char>(event.text[0]);
			if (c >= 1 && c <= 26)
				shortcut = static_cast<char>('a' + c - 1);
			else
				shortcut = static_cast<char>(std::tolower(c));
		}
		switch (shortcut) {
		case 'a':
			selectAll(edit);
			return false;
		case 'c':
			copySelection(ui->window, edit);
			return false;
		case 'x':
			cutSelection(ui->window, edit);
			return true;
		case 'v':
			pasteInto(ui->window, edit);
			return false;
		default:
			return false;
		}
	}

	switch (key.key) {
	case WGUI_KEY_TEXT:
		if (!edit->readOnly) {
			insertText(edit, event.text);
			return true;
		}
		return false;
	case WGUI_KEY_BACKSPACE:
		if (edit->readOnly)
			return false;
		if (edit->anchor != edit->cursor) {
			deleteSelection(edit);
		} else if (edit->cursor > 0) {
			size_t start = previousCodepoint(edit->text, edit->cursor);
			edit->text.erase(start, edit->cursor - start);
			edit->cursor = start;
			edit->anchor = start;
		}
		return true;
	case WGUI_KEY_DELETE:
		if (edit->readOnly)
			return false;
		if (edit->anchor != edit->cursor) {
			deleteSelection(edit);
		} else if (edit->cursor < edit->text.size()) {
			size_t end = nextCodepoint(edit->text, edit->cursor);
			edit->text.erase(edit->cursor, end - edit->cursor);
		}
		return true;
	case WGUI_KEY_LEFT:
		edit->cursor = previousCodepoint(edit->text, edit->cursor);
		if (!key.shift)
			edit->anchor = edit->cursor;
		return false;
	case WGUI_KEY_RIGHT:
		edit->cursor = nextCodepoint(edit->text, edit->cursor);
		if (!key.shift)
			edit->anchor = edit->cursor;
		return false;
	case WGUI_KEY_HOME:
		edit->cursor = 0;
		if (!key.shift)
			edit->anchor = 0;
		return false;
	case WGUI_KEY_END:
		edit->cursor = edit->text.size();
		if (!key.shift)
			edit->anchor = edit->cursor;
		return false;
	case WGUI_KEY_ESCAPE:
		edit->anchor = edit->cursor;
		return false;
	case WGUI_KEY_TAB:
		cycleFocus(ui, key.shift);
		return false;
	default:
		return false;
	}
}

bool processTextEdit(wgui_ui* ui, wgui_text_edit* edit, wgui_rect rect,
	bool multiline) {
	bool changed = edit->dirty;
	edit->dirty = false;
	edit->multiline = multiline;
	ui->nextTextEdits.push_back(edit);
	for (wgui_ui_event& event : ui->events) {
		if (event.consumed)
			continue;
		if (event.type == wgui_ui_event::Key && ui->focused == edit) {
			if (handleEditKey(ui, edit, event))
				changed = true;
			event.consumed = true;
		} else if (event.type == wgui_ui_event::Motion) {
			if (edit->dragging) {
				setFont(ui->cr);
				edit->cursor = indexAt(ui, edit->text, event.pointer.x,
					event.pointer.y, rect, multiline);
				event.consumed = true;
			} else if (inside(rect, event.pointer.x, event.pointer.y)) {
				event.consumed = true;
			}
		} else if (event.type == wgui_ui_event::Button) {
			const wgui_pointer_event& pointer = event.pointer;
			if (pointer.button == WGUI_MOUSE_LEFT && pointer.pressed &&
				inside(rect, pointer.x, pointer.y)) {
				ui->focused = edit;
				setFont(ui->cr);
				edit->cursor = indexAt(ui, edit->text, pointer.x,
					pointer.y, rect, multiline);
				edit->anchor = edit->cursor;
				edit->dragging = true;
				event.consumed = true;
			} else if (pointer.button == WGUI_MOUSE_LEFT &&
				!pointer.pressed && edit->dragging) {
				edit->dragging = false;
				event.consumed = true;
			} else if (pointer.button == WGUI_MOUSE_RIGHT &&
				pointer.pressed &&
				inside(rect, pointer.x, pointer.y)) {
				ui->focused = edit;
				setFont(ui->cr);
				edit->cursor = indexAt(ui, edit->text, pointer.x,
					pointer.y, rect, multiline);
				edit->anchor = edit->cursor;
				std::vector<wgui_popup_item> items;
				if (!edit->readOnly) {
					items.push_back({ "Cut", [ui, edit]() {
						cutSelection(ui->window, edit);
					} });
				}
				items.push_back({ "Copy", [ui, edit]() {
					copySelection(ui->window, edit);
				} });
				if (!edit->readOnly) {
					items.push_back({ "Paste", [ui, edit]() {
						pasteInto(ui->window, edit);
					} });
				}
				items.push_back({ "Select All", [edit]() {
					selectAll(edit);
				} });
				openPopup(ui, pointer.x, pointer.y, std::move(items));
				event.consumed = true;
			}
		}
	}
	if (edit->dirty) {
		edit->dirty = false;
		changed = true;
	}
	return changed;
}

} // namespace

extern "C" {

wgui_ui* wgui_ui_create(wgui_window* window) {
	if (!window)
		return nullptr;
	wgui_ui* ui = new wgui_ui();
	ui->window = window;
	window->ui = ui;
	return ui;
}

void wgui_ui_destroy(wgui_ui* ui) {
	if (!ui)
		return;
	if (ui->window && ui->window->ui == ui)
		ui->window->ui = nullptr;
	delete ui;
}

void wgui_ui_focus(wgui_ui* ui, wgui_text_edit* edit) {
	if (ui)
		ui->focused = edit;
}

void wgui_ui_begin(wgui_ui* ui, cairo_t* cr, int width, int height) {
	if (!ui)
		return;
	ui->cr = cr;
	ui->width = width;
	ui->height = height;
	ui->frame = true;
	ui->nextTextEdits.clear();
	handlePopupEvents(ui);
}

void wgui_ui_end(wgui_ui* ui) {
	if (!ui || !ui->frame)
		return;
	drawPopup(ui);

	bool clickedOutside = false;
	for (const wgui_ui_event& event : ui->events) {
		if (!event.consumed && event.type == wgui_ui_event::Button &&
			event.pointer.button == WGUI_MOUSE_LEFT && event.pointer.pressed)
			clickedOutside = true;
	}
	if (clickedOutside)
		ui->focused = nullptr;

	for (wgui_ui_event& event : ui->events) {
		if (event.consumed)
			continue;
		if (event.type == wgui_ui_event::Key) {
			if (ui->window->callbacks.key) {
				event.key.text = event.text.c_str();
				ui->window->callbacks.key(&event.key,
					ui->window->userdata);
			}
		} else if (event.type == wgui_ui_event::Motion) {
			if (ui->window->callbacks.pointer_motion)
				ui->window->callbacks.pointer_motion(&event.pointer,
					ui->window->userdata);
		} else if (event.type == wgui_ui_event::Button) {
			if (ui->window->callbacks.pointer_button)
				ui->window->callbacks.pointer_button(&event.pointer,
					ui->window->userdata);
		}
	}
	ui->events.clear();
	ui->textEdits = ui->nextTextEdits;
	ui->frame = false;
}

wgui_text_edit* wgui_text_edit_create(void) {
	return new wgui_text_edit();
}

void wgui_text_edit_destroy(wgui_text_edit* edit) {
	delete edit;
}

void wgui_text_edit_set_text(wgui_text_edit* edit, const char* text) {
	if (!edit)
		return;
	std::string value = text ? text : "";
	if (value == edit->text)
		return;
	edit->text = std::move(value);
	edit->cursor = std::min(edit->cursor, edit->text.size());
	edit->anchor = std::min(edit->anchor, edit->text.size());
}

const char* wgui_text_edit_get_text(const wgui_text_edit* edit) {
	return edit ? edit->text.c_str() : "";
}

void wgui_text_edit_set_max_length(wgui_text_edit* edit, size_t max_length) {
	if (edit)
		edit->maxLength = max_length;
}

void wgui_text_edit_set_read_only(wgui_text_edit* edit, bool read_only) {
	if (edit)
		edit->readOnly = read_only;
}

wgui_combo* wgui_combo_create(int selected) {
	wgui_combo* combo = new wgui_combo();
	combo->selected = selected > 0 ? selected : 0;
	return combo;
}

void wgui_combo_destroy(wgui_combo* combo) {
	delete combo;
}

int wgui_combo_selected(const wgui_combo* combo) {
	return combo ? combo->selected : 0;
}

void wgui_label(wgui_ui* ui, wgui_rect rect, const char* text) {
	if (!ui || !ui->cr || !text)
		return;
	setFont(ui->cr);
	cairo_set_source_rgb(ui->cr, 0, 0, 0);
	cairo_move_to(ui->cr, rect.x, rect.y + rect.height - 9);
	cairo_show_text(ui->cr, text);
}

bool wgui_button(wgui_ui* ui, wgui_rect rect, const char* label) {
	if (!ui || !ui->cr || !label)
		return false;
	bool clicked = false;
	for (wgui_ui_event& event : ui->events) {
		if (event.consumed || event.type != wgui_ui_event::Button)
			continue;
		if (event.pointer.button == WGUI_MOUSE_LEFT &&
			event.pointer.pressed &&
			inside(rect, event.pointer.x, event.pointer.y)) {
			clicked = true;
			event.consumed = true;
		}
	}

	setFont(ui->cr);
	cairo_set_line_width(ui->cr, 1);
	cairo_set_source_rgb(ui->cr, 0, 0, 0);
	cairo_rectangle(ui->cr, rect.x + 0.5, rect.y + 0.5,
		rect.width - 1, rect.height - 1);
	cairo_stroke(ui->cr);
	double width = textAdvance(ui->cr, label);
	cairo_move_to(ui->cr, rect.x + (rect.width - width) / 2,
		rect.y + rect.height - 9);
	cairo_show_text(ui->cr, label);
	return clicked;
}

bool wgui_checkbox(wgui_ui* ui, wgui_rect rect, const char* label,
	bool* checked) {
	if (!ui || !ui->cr || !checked)
		return false;
	bool toggled = false;
	for (wgui_ui_event& event : ui->events) {
		if (event.consumed || event.type != wgui_ui_event::Button)
			continue;
		if (event.pointer.button == WGUI_MOUSE_LEFT &&
			event.pointer.pressed &&
			inside(rect, event.pointer.x, event.pointer.y)) {
			*checked = !*checked;
			toggled = true;
			event.consumed = true;
		}
	}

	setFont(ui->cr);
	cairo_set_line_width(ui->cr, 1);
	cairo_set_source_rgb(ui->cr, 0, 0, 0);
	int boxY = rect.y + 8;
	cairo_rectangle(ui->cr, rect.x + 0.5, boxY + 0.5, 15, 15);
	cairo_stroke(ui->cr);
	if (*checked) {
		cairo_move_to(ui->cr, rect.x + 3, boxY + 8);
		cairo_line_to(ui->cr, rect.x + 7, boxY + 12);
		cairo_line_to(ui->cr, rect.x + 14, boxY + 3);
		cairo_stroke(ui->cr);
	}
	if (label) {
		cairo_move_to(ui->cr, rect.x + 22, rect.y + 21);
		cairo_show_text(ui->cr, label);
	}
	return toggled;
}

bool wgui_dropdown(wgui_ui* ui, wgui_rect rect, const char* const* items,
	int item_count, wgui_combo* combo) {
	if (!ui || !ui->cr || !items || item_count <= 0 || !combo)
		return false;
	if (combo->selected < 0 || combo->selected >= item_count)
		combo->selected = 0;

	for (wgui_ui_event& event : ui->events) {
		if (event.consumed || event.type != wgui_ui_event::Button)
			continue;
		if (event.pointer.button == WGUI_MOUSE_LEFT &&
			event.pointer.pressed &&
			inside(rect, event.pointer.x, event.pointer.y)) {
			std::vector<wgui_popup_item> popup;
			for (int i = 0; i < item_count; ++i) {
				popup.push_back({ items[i], [combo, i]() {
					combo->selected = i;
					combo->changed = true;
				} });
			}
			openPopup(ui, rect.x, rect.y + rect.height, std::move(popup));
			event.consumed = true;
		}
	}

	cairo_t* cr = ui->cr;
	setFont(cr);
	cairo_set_line_width(cr, 1);
	cairo_set_source_rgb(cr, 0, 0, 0);
	cairo_rectangle(cr, rect.x + 0.5, rect.y + 0.5, rect.width - 1,
		rect.height - 1);
	cairo_stroke(cr);

	const char* label = items[combo->selected];
	cairo_move_to(cr, rect.x + 6, rect.y + rect.height - 9);
	cairo_show_text(cr, label);

	int cx = rect.x + rect.width - 12;
	int cy = rect.y + rect.height / 2;
	cairo_move_to(cr, cx - 4, cy - 2);
	cairo_line_to(cr, cx + 4, cy - 2);
	cairo_line_to(cr, cx, cy + 3);
	cairo_close_path(cr);
	cairo_fill(cr);

	bool changed = combo->changed;
	combo->changed = false;
	return changed;
}

bool wgui_text_input(wgui_ui* ui, wgui_rect rect, wgui_text_edit* edit) {
	if (!ui || !ui->cr || !edit)
		return false;
	bool changed = processTextEdit(ui, edit, rect, false);

	cairo_t* cr = ui->cr;
	setFont(cr);
	drawEditFrame(cr, rect, ui->focused == edit);

	cairo_save(cr);
	cairo_rectangle(cr, rect.x + 1, rect.y + 1, rect.width - 2,
		rect.height - 2);
	cairo_clip(cr);

	double baseline = rect.y + rect.height - 10;
	size_t from;
	size_t to;
	textSelection(*edit, &from, &to);
	if (from < to) {
		double x1 = textAdvance(cr, edit->text.substr(0, from));
		double x2 = textAdvance(cr, edit->text.substr(0, to));
		cairo_set_source_rgb(cr, 0.72, 0.85, 1.0);
		cairo_rectangle(cr, rect.x + 6 + x1, baseline - kFontSize,
			x2 - x1, kRowHeight - 2);
		cairo_fill(cr);
		cairo_set_source_rgb(cr, 0, 0, 0);
	}

	cairo_move_to(cr, rect.x + 6, baseline);
	cairo_show_text(cr, edit->text.c_str());
	if (ui->focused == edit) {
		double x = rect.x + 6 + textAdvance(cr,
			edit->text.substr(0, edit->cursor));
		cairo_move_to(cr, x, baseline - kFontSize);
		cairo_line_to(cr, x, baseline + 4);
		cairo_stroke(cr);
	}
	cairo_restore(cr);
	return changed;
}

void wgui_text_view(wgui_ui* ui, wgui_rect rect, wgui_text_edit* view) {
	if (!ui || !ui->cr || !view)
		return;
	processTextEdit(ui, view, rect, true);

	cairo_t* cr = ui->cr;
	setFont(cr);
	drawEditFrame(cr, rect, ui->focused == view);

	cairo_save(cr);
	cairo_rectangle(cr, rect.x + 2, rect.y + 2, rect.width - 4,
		rect.height - 4);
	cairo_clip(cr);
	size_t from;
	size_t to;
	textSelection(*view, &from, &to);
	drawMultiline(cr, view->text, rect, from, to);
	cairo_restore(cr);
}

void wgui_title_bar(wgui_ui* ui, wgui_window* window, wgui_rect rect,
	const char* title) {
	if (!ui || !ui->cr || !window || wgui_window_server_decorated(window))
		return;

	int closeX = rect.x + rect.width - 40;
	int maxX = closeX - 40;
	int minX = maxX - 40;
	for (wgui_ui_event& event : ui->events) {
		if (event.consumed || event.type != wgui_ui_event::Button)
			continue;
		const wgui_pointer_event& pointer = event.pointer;
		if (!inside(rect, pointer.x, pointer.y))
			continue;
		if (pointer.button == WGUI_MOUSE_LEFT && pointer.pressed) {
			if (pointer.x >= closeX)
				wgui_window_close(window);
			else if (pointer.x >= maxX)
				wgui_window_toggle_maximize(window);
			else if (pointer.x >= minX)
				wgui_window_minimize(window);
			else
				wgui_window_move(window, pointer.serial);
			event.consumed = true;
		} else {
			event.consumed = true;
		}
	}

	cairo_t* cr = ui->cr;
	cairo_set_source_rgb(cr, 0.16, 0.16, 0.18);
	cairo_rectangle(cr, rect.x, rect.y, rect.width, rect.height);
	cairo_fill(cr);

	setFont(cr);
	cairo_set_font_size(cr, 13);
	cairo_set_source_rgb(cr, 1, 1, 1);
	const char* text = title ? title : "";
	cairo_text_extents_t extents;
	cairo_text_extents(cr, text, &extents);
	cairo_move_to(cr, rect.x + (rect.width - extents.width) / 2 -
		extents.x_bearing, rect.y + 23);
	cairo_show_text(cr, text);

	cairo_set_line_width(cr, 1.2);
	cairo_move_to(cr, minX + 12, rect.y + 18);
	cairo_line_to(cr, minX + 28, rect.y + 18);
	cairo_stroke(cr);
	if (wgui_window_is_maximized(window)) {
		cairo_rectangle(cr, maxX + 12, rect.y + 14, 12, 12);
		cairo_rectangle(cr, maxX + 16, rect.y + 11, 12, 12);
	} else {
		cairo_rectangle(cr, maxX + 12, rect.y + 13, 16, 12);
	}
	cairo_stroke(cr);
	cairo_move_to(cr, closeX + 13, rect.y + 13);
	cairo_line_to(cr, closeX + 27, rect.y + 27);
	cairo_move_to(cr, closeX + 27, rect.y + 13);
	cairo_line_to(cr, closeX + 13, rect.y + 27);
	cairo_stroke(cr);
	cairo_set_font_size(cr, kFontSize);
}

} // extern "C"
