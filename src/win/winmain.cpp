// WinHexCalc -- Windows (Win32) front end.
//
// Draws the input box, output box, "Always on Top" checkbox and the
// 16/32/64-bit dropdown, and shows the evaluated result using the
// shared formatter in src/core/outputformat.cpp.
//
// All sizes are written for a 96-DPI display and converted with
// scale() below, so the window looks right on high-DPI screens.
#include <windows.h>
#include <commctrl.h>
#include "hexcalc.h"
#include "outputformat.h"
#include "test.h"

#if _DEBUG
#pragma comment(linker, "/SUBSYSTEM:console /ENTRY:WinMainCRTStartup ")
#endif

// IDs for the controls created in WM_CREATE, so WM_COMMAND can
// tell which control a message came from.
#define IDC_MAIN_INPUT 101
#define IDC_MAIN_OUTPUT 102
#define IDC_ALWAYSTOP_CHECKBOX 103
#define IDC_BITWIDTH_COMBO 104
#define IDC_APP_ICON 1  // icon resource id in hexcalc.rc (keep in sync)
#pragma comment( lib, "comctl32.lib")
#pragma comment(linker,"\"/manifestdependency:type='win32' \
name='Microsoft.Windows.Common-Controls' version='6.0.0.0' \
processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

const char g_windowClassName[] = "WinHexCalc";

// Current display DPI (dots per inch). Layout values are written
// for 96 DPI and converted with scale() below; this starts at the
// standard 96 and is replaced with the real value for the window
// (WM_CREATE) and whenever it changes (WM_DPICHANGED).
static int g_dpi = 96;

// Convert a size measured at 96 DPI into real pixels on this
// display: at 192 DPI, scale(100) is 200.
static int scale(int value)
{
	return MulDiv(value, g_dpi, 96);
}

// DPI of the monitor this window is on. Windows 10 and later can
// report it per-window; older versions only have the screen-wide
// value, which the fallback below reads from a device context.
static UINT windowDpi(HWND window)
{
	typedef UINT (WINAPI *GetDpiForWindowFn)(HWND);
	GetDpiForWindowFn getDpiForWindow = (GetDpiForWindowFn)GetProcAddress(GetModuleHandleA("user32.dll"), "GetDpiForWindow");
	if (getDpiForWindow)
		return getDpiForWindow(window);

	HDC deviceContext = GetDC(window);
	UINT dpi = GetDeviceCaps(deviceContext, LOGPIXELSX);
	ReleaseDC(window, deviceContext);
	return dpi;
}

// DPI of the whole screen, used once at startup, before any
// window exists yet.
static UINT screenDpi()
{
	HDC deviceContext = GetDC(NULL);
	UINT dpi = GetDeviceCaps(deviceContext, LOGPIXELSX);
	ReleaseDC(NULL, deviceContext);
	return dpi;
}

static void enableDpiAwareness()
{
	// Ask Windows to keep our pixels sharp instead of stretching the
	// whole window: per-monitor v2 awareness on Windows 10 1703+,
	// falling back to the older system-DPI-aware mode (Vista+).
	typedef BOOL (WINAPI *SetProcessDpiAwarenessContextFn)(HANDLE);
	SetProcessDpiAwarenessContextFn setContext = (SetProcessDpiAwarenessContextFn)GetProcAddress(GetModuleHandleA("user32.dll"), "SetProcessDpiAwarenessContext");
	if (setContext && setContext((HANDLE)-4)) // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2
		return;

	typedef BOOL (WINAPI *SetProcessDPIAwareFn)();
	SetProcessDPIAwareFn setAware = (SetProcessDPIAwareFn)GetProcAddress(GetModuleHandleA("user32.dll"), "SetProcessDPIAware");
	if (setAware)
		setAware();
}

static HFONT createScaledFont()
{
	// Courier New is monospace, so the output columns line up. The
	// negative height asks CreateFont for that character height,
	// in pixels, scaled for the current DPI.
	return CreateFont(-scale(17), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY, FF_DONTCARE, "Courier New");
}

// Display width selected in the dropdown, in bits: index 0, 1, 2
// means 16, 32, 64. Anything unexpected (including no selection)
// also means 64.
static int currentBitWidth(HWND bitWidthDropdown)
{
	switch (SendMessage(bitWidthDropdown, CB_GETCURSEL, 0, 0))
	{
	case 0: return 16;
	case 1: return 32;
	default: return 64;
	}
}

static void updateOutput(HWND inputEdit, HWND outputEdit, HWND bitWidthDropdown)
{
	char inputText[256];

	GetWindowText(inputEdit, inputText, sizeof(inputText));
	if (!inputText[0])
	{
		SetWindowText(outputEdit, "");
		return;
	}

	Evaluate eval;
	int64_t result = eval.Eval(inputText);

	// Show the result at the selected width. The Windows edit control
	// needs CRLF line endings; the formatting itself is shared with
	// the Wayland front end (see src/core/outputformat.cpp).
	char outputString[512];
	formatResult(result, currentBitWidth(bitWidthDropdown), "\r\n", outputString, sizeof(outputString));
	SetWindowText(outputEdit, outputString);
}

// Handle every message sent to our window. The controls are kept
// in static variables so each case below can reach them.
LRESULT CALLBACK WndProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
	static HWND outputEdit;
	static HWND inputEdit;
	static HWND alwaysOnTopCheckBox;
	static HWND bitWidthDropdown;
	static HBRUSH whiteBrush;
	static HFONT scaledFont;

	switch (message)
	{
		case WM_CREATE:
		{
			g_dpi = windowDpi(window);

			outputEdit = CreateWindowEx(WS_EX_CLIENTEDGE, "EDIT", "",
				WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL,
				0, 0, 0, 0, window, (HMENU)IDC_MAIN_OUTPUT, GetModuleHandle(NULL), NULL);
			if (outputEdit == NULL)
				MessageBox(window, "Could not create edit box.", "Error", MB_OK | MB_ICONERROR);

			inputEdit = CreateWindowEx(WS_EX_CLIENTEDGE, "EDIT", "",
				WS_CHILD | WS_VISIBLE,
				0, 0, 0, 0, window, (HMENU)IDC_MAIN_INPUT, GetModuleHandle(NULL), NULL);
			if (inputEdit == NULL)
				MessageBox(window, "Could not create edit box.", "Error", MB_OK | MB_ICONERROR);

			alwaysOnTopCheckBox = CreateWindowEx(0, "BUTTON", "Always on Top",
				WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
				0, 0, 0, 0,
				window, (HMENU)IDC_ALWAYSTOP_CHECKBOX, GetModuleHandle(NULL), NULL);
			if (alwaysOnTopCheckBox == NULL)
				MessageBox(window, "Could not create check box.", "Error", MB_OK | MB_ICONERROR);

			bitWidthDropdown = CreateWindowEx(0, "COMBOBOX", "",
				WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | WS_VSCROLL,
				0, 0, 0, 0,
				window, (HMENU)IDC_BITWIDTH_COMBO, GetModuleHandle(NULL), NULL);
			if (bitWidthDropdown == NULL)
				MessageBox(window, "Could not create combo box.", "Error", MB_OK | MB_ICONERROR);
			// Fill the dropdown, and select "64-bit" (index 2) by default.
			SendMessage(bitWidthDropdown, CB_ADDSTRING, 0, (LPARAM)"16-bit");
			SendMessage(bitWidthDropdown, CB_ADDSTRING, 0, (LPARAM)"32-bit");
			SendMessage(bitWidthDropdown, CB_ADDSTRING, 0, (LPARAM)"64-bit");
			SendMessage(bitWidthDropdown, CB_SETCURSEL, 2, 0);

			scaledFont = createScaledFont();

			whiteBrush = CreateSolidBrush(RGB(255, 255, 255));

			SendMessage(inputEdit, WM_SETFONT, (WPARAM)scaledFont, MAKELPARAM(FALSE, 0));
			SendMessage(outputEdit, WM_SETFONT, (WPARAM)scaledFont, MAKELPARAM(FALSE, 0));
			SendMessage(bitWidthDropdown, WM_SETFONT, (WPARAM)scaledFont, MAKELPARAM(FALSE, 0));
			SendMessage(alwaysOnTopCheckBox, WM_SETFONT, (WPARAM)scaledFont, MAKELPARAM(FALSE, 0));

			// Put keyboard focus in the input box.
			SetFocus(inputEdit);

			break;
		}
		case WM_SIZE:
		{
			// Layout: input at the top, output filling the middle, and
			// the dropdown + checkbox along the bottom. Sizes go
			// through scale() so they follow the display DPI.

			RECT clientRect;
			GetClientRect(window, &clientRect);
			SetWindowPos(outputEdit, NULL, scale(10), scale(50), clientRect.right - scale(20), clientRect.bottom - scale(100), SWP_NOZORDER);
			SetWindowPos(inputEdit, NULL, scale(10), scale(10), clientRect.right - scale(20), scale(30), SWP_NOZORDER);
			SetWindowPos(alwaysOnTopCheckBox, NULL, clientRect.right - scale(170), clientRect.bottom - scale(40), scale(160), scale(30), SWP_NOZORDER);
			SetWindowPos(bitWidthDropdown, NULL, scale(10), clientRect.bottom - scale(40), scale(100), scale(200), SWP_NOZORDER);
			break;
		}
		case WM_DPICHANGED:
		{
			// The window moved to a display with a different DPI (or
			// the DPI changed): take the size and position Windows
			// suggests, and rebuild the font at the new scale
			// (deleting the old one at the end of this case).
			g_dpi = HIWORD(wParam);
			RECT* suggestedRect = (RECT*)lParam;
			SetWindowPos(window, NULL, suggestedRect->left, suggestedRect->top,
				suggestedRect->right - suggestedRect->left, suggestedRect->bottom - suggestedRect->top,
				SWP_NOZORDER | SWP_NOACTIVATE);

			HFONT newFont = createScaledFont();
			SendMessage(inputEdit, WM_SETFONT, (WPARAM)newFont, MAKELPARAM(FALSE, 0));
			SendMessage(outputEdit, WM_SETFONT, (WPARAM)newFont, MAKELPARAM(FALSE, 0));
			SendMessage(bitWidthDropdown, WM_SETFONT, (WPARAM)newFont, MAKELPARAM(FALSE, 0));
			SendMessage(alwaysOnTopCheckBox, WM_SETFONT, (WPARAM)newFont, MAKELPARAM(FALSE, 0));
			if (scaledFont)
				DeleteObject(scaledFont);
			scaledFont = newFont;
			break;
		}
		case WM_COMMAND:
		{
			// Typing in the input, or changing the dropdown, means the
			// output is out of date: re-evaluate it.
			if (lParam == (LPARAM)inputEdit && HIWORD(wParam) == EN_CHANGE)
			{
				updateOutput(inputEdit, outputEdit, bitWidthDropdown);
			}
			else if (lParam == (LPARAM)bitWidthDropdown && HIWORD(wParam) == CBN_SELCHANGE)
			{
				updateOutput(inputEdit, outputEdit, bitWidthDropdown);
			}
			else if (HIWORD(wParam) == BN_CLICKED && LOWORD(wParam) == IDC_ALWAYSTOP_CHECKBOX)
			{
				// "Always on Top" toggled: pin the window above all
				// others while the box is checked; unpin it when not.
				RECT windowRect;
				GetWindowRect(window, &windowRect);

				LRESULT checkState = SendMessage((HWND)lParam, BM_GETCHECK, 0, 0);

				SetWindowPos(window,
					checkState == BST_CHECKED ? HWND_TOPMOST : HWND_NOTOPMOST,
					windowRect.left, windowRect.top, windowRect.right - windowRect.left, windowRect.bottom - windowRect.top,
					SWP_SHOWWINDOW);
			}
			break;
		}
		case WM_CTLCOLORSTATIC:
		{
			HDC deviceContext = (HDC)wParam;
			HWND staticControl = (HWND)lParam;
			// The checkbox should sit on a white background like the
			// edit boxes, not the default dialog grey, so return our
			// white brush for it.
			if (staticControl == alwaysOnTopCheckBox)
			{
				SetBkMode(deviceContext, TRANSPARENT);
				SetTextColor(deviceContext, RGB(0, 0, 0));
				return (LRESULT)whiteBrush;
			}
			break;
		}
		case WM_CLOSE:
			DestroyWindow(window);
			break;
		case WM_DESTROY:
			PostQuitMessage(0);
			break;
		default:
			return DefWindowProc(window, message, wParam, lParam);
	}
	return 0;
}

int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE, LPSTR, int nCmdShow)
{

	// Debug builds only: run the core evaluator tests at startup
	// (they assert in place; see src/core/test.cpp).
#ifdef _DEBUG
	testHexCalc();
#endif

	WNDCLASSEX windowClass;
	HWND window;
	MSG message;

	enableDpiAwareness();
	g_dpi = screenDpi();


	// Register our window class, pointing it at WndProc above.
	windowClass.cbSize = sizeof(WNDCLASSEX);
	windowClass.style = 0;
	windowClass.lpfnWndProc = WndProc;
	windowClass.cbClsExtra = 0;
	windowClass.cbWndExtra = 0;
	windowClass.hInstance = hInstance;
	windowClass.hIcon = LoadIcon(hInstance, MAKEINTRESOURCE(IDC_APP_ICON));
	windowClass.hCursor = LoadCursor(NULL, IDC_ARROW);
	windowClass.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
	windowClass.lpszMenuName = NULL;
	windowClass.lpszClassName = g_windowClassName;
	windowClass.hIconSm = LoadIcon(hInstance, MAKEINTRESOURCE(IDC_APP_ICON));
	InitCommonControls();
	if (!RegisterClassEx(&windowClass))
	{
		MessageBox(NULL, "Window Registration Failed!", "Error!",
			MB_ICONEXCLAMATION | MB_OK);
		return 0;
	}

	// Create the main window (630x400 at 96 DPI, scaled).
	window = CreateWindowEx(
		WS_EX_CLIENTEDGE,
		g_windowClassName,
		"WinHexCalc " WINHEXCALC_VERSION " - https://www.github.com/azlan/WinHexCalc",
		WS_OVERLAPPEDWINDOW,
		CW_USEDEFAULT, CW_USEDEFAULT, scale(630), scale(400),
		NULL, NULL, hInstance, NULL);

	if (window == NULL)
	{
		MessageBox(NULL, "Window Creation Failed!", "Error!",
			MB_ICONEXCLAMATION | MB_OK);
		return 0;
	}

	ShowWindow(window, nCmdShow);
	UpdateWindow(window);

	// Message loop: fetch each message, translate keystrokes, and
	// dispatch it to WndProc. Runs until the window is destroyed.
	while (GetMessage(&message, NULL, 0, 0) > 0)
	{
		TranslateMessage(&message);
		DispatchMessage(&message);
	}
	return message.wParam;
}
