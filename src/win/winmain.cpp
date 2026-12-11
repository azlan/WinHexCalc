#include <windows.h>
#include <commctrl.h>
#include "hexcalc.h"
#include "test.h"

#if _DEBUG
#pragma comment(linker, "/SUBSYSTEM:console /ENTRY:WinMainCRTStartup ")
#endif

#define IDC_MAIN_INPUT	101
#define IDC_MAIN_OUTPUT	102
#define IDC_ALWAYSTOP_CHECKBOX 103
#define IDC_BITWIDTH_COMBO 104
#pragma comment( lib, "comctl32.lib") 
#pragma comment(linker,"\"/manifestdependency:type='win32' \
name='Microsoft.Windows.Common-Controls' version='6.0.0.0' \
processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

const char g_szClassName[] = "WinHexCalc";

static int g_dpi = 96;

static int scale(int value)
{
	return MulDiv(value, g_dpi, 96);
}

static UINT windowDpi(HWND hwnd)
{
	typedef UINT (WINAPI *GetDpiForWindowFn)(HWND);
	GetDpiForWindowFn getDpiForWindow = (GetDpiForWindowFn)GetProcAddress(GetModuleHandleA("user32.dll"), "GetDpiForWindow");
	if (getDpiForWindow)
		return getDpiForWindow(hwnd);

	HDC hdc = GetDC(hwnd);
	UINT dpi = GetDeviceCaps(hdc, LOGPIXELSX);
	ReleaseDC(hwnd, hdc);
	return dpi;
}

static UINT screenDpi()
{
	HDC hdc = GetDC(NULL);
	UINT dpi = GetDeviceCaps(hdc, LOGPIXELSX);
	ReleaseDC(NULL, hdc);
	return dpi;
}

static void enableDpiAwareness()
{
	// Per-monitor v2 (Windows 10 1703+), then system DPI aware (Vista+).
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
	return CreateFont(-scale(17), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY, FF_DONTCARE, "Courier New");
}

static int currentBitWidth(HWND hBitWidth)
{
	switch (SendMessage(hBitWidth, CB_GETCURSEL, 0, 0))
	{
	case 0: return 16;
	case 1: return 32;
	default: return 64;
	}
}

static void formatBinary(uint64_t value, int bits, char* out)
{
	int pos = 0;
	for (int bit = bits - 1; bit >= 0; --bit)
	{
		if (bit != bits - 1 && (bits - 1 - bit) % 8 == 0)
			out[pos++] = '-';
		out[pos++] = ((value >> bit) & 1) ? '1' : '0';
	}
	out[pos] = 0;
}

static void updateOutput(HWND hInput, HWND hOutput, HWND hBitWidth)
{
	char buffer[256];
	char outputString[512];
	char binaryOutput[128];
	char binaryBlock[128];

	GetWindowText(hInput, buffer, sizeof(buffer));
	if (!buffer[0])
	{
		SetWindowText(hOutput, "");
		return;
	}

	Evaluate eval;
	int64_t result = eval.Eval(buffer);

	int bits = currentBitWidth(hBitWidth);
	uint64_t mask = bits == 64 ? ~0ull : ((1ull << bits) - 1);
	uint64_t unsignedResult = static_cast<uint64_t>(result) & mask;
	int64_t signedResult = static_cast<int64_t>(unsignedResult);
	if (bits < 64 && (unsignedResult & (1ull << (bits - 1))))
		signedResult = static_cast<int64_t>(unsignedResult | ~mask);

	char text[9] = {};
	for (int i = 0; i < bits / 8; ++i)
	{
		unsigned char c = static_cast<unsigned char>((unsignedResult >> (i * 8)) & 0xff);
		text[i] = (c >= 32 && c < 127) ? static_cast<char>(c) : '.';
	}

	if (bits == 64)
	{
		char high[80];
		formatBinary(unsignedResult >> 32, 32, high);
		formatBinary(unsignedResult & 0xffffffff, 32, binaryOutput);
		snprintf(binaryBlock, sizeof(binaryBlock), " Binary  : %s\r\n           %s", high, binaryOutput);
	}
	else
	{
		formatBinary(unsignedResult, bits, binaryOutput);
		snprintf(binaryBlock, sizeof(binaryBlock), " Binary  : %s", binaryOutput);
	}

	snprintf(outputString, sizeof(outputString),
		" Signed  : %lld\r\n"
		"\r\n"
		" Unsigned: %llu\r\n"
		"\r\n"
		" Hex     : 0x%0*llX\r\n"
		"\r\n"
		"%s\r\n"
		"\r\n"
		" String  : %s",
		static_cast<long long>(signedResult),
		static_cast<unsigned long long>(unsignedResult),
		bits / 4, static_cast<unsigned long long>(unsignedResult),
		binaryBlock, text);
	SetWindowText(hOutput, outputString);
}

// Step 4: the Window Procedure
LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
	static HWND hOutput;
	static HWND hInput;
	static HWND hAlwaysTop;
	static HWND hBitWidth;
	static HBRUSH hBrush;
	static HFONT hFont;

	switch (msg)
	{
		case WM_CREATE:
		{
			g_dpi = windowDpi(hwnd);

			hOutput = CreateWindowEx(WS_EX_CLIENTEDGE, "EDIT", "",
				WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL,
				0, 0, 0, 0, hwnd, (HMENU)IDC_MAIN_OUTPUT, GetModuleHandle(NULL), NULL);
			if (hOutput == NULL)
				MessageBox(hwnd, "Could not create edit box.", "Error", MB_OK | MB_ICONERROR);

			hInput = CreateWindowEx(WS_EX_CLIENTEDGE, "EDIT", "",
				WS_CHILD | WS_VISIBLE,
				0, 0, 0, 0, hwnd, (HMENU)IDC_MAIN_INPUT, GetModuleHandle(NULL), NULL);
			if (hOutput == NULL)
				MessageBox(hwnd, "Could not create edit box.", "Error", MB_OK | MB_ICONERROR);

			hAlwaysTop = CreateWindowEx(0, "BUTTON", "Always on Top",
				WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
				0, 0, 0, 0,
				hwnd, (HMENU)IDC_ALWAYSTOP_CHECKBOX, GetModuleHandle(NULL), NULL);
			if (hAlwaysTop == NULL)
				MessageBox(hwnd, "Could not create check box.", "Error", MB_OK | MB_ICONERROR);

			hBitWidth = CreateWindowEx(0, "COMBOBOX", "",
				WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | WS_VSCROLL,
				0, 0, 0, 0,
				hwnd, (HMENU)IDC_BITWIDTH_COMBO, GetModuleHandle(NULL), NULL);
			if (hBitWidth == NULL)
				MessageBox(hwnd, "Could not create combo box.", "Error", MB_OK | MB_ICONERROR);
			SendMessage(hBitWidth, CB_ADDSTRING, 0, (LPARAM)"16-bit");
			SendMessage(hBitWidth, CB_ADDSTRING, 0, (LPARAM)"32-bit");
			SendMessage(hBitWidth, CB_ADDSTRING, 0, (LPARAM)"64-bit");
			SendMessage(hBitWidth, CB_SETCURSEL, 2, 0);

			hFont = createScaledFont();
			//hfDefault=CreateFont(-17,0,0,0,FW_NORMAL,0,0,0,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,DEFAULT_QUALITY,FF_DONTCARE,"Consolas");

			hBrush = CreateSolidBrush(RGB(255, 255, 255));

			//hfDefault = GetStockObject(DEFAULT_GUI_FONT);
			SendMessage(hInput, WM_SETFONT, (WPARAM)hFont, MAKELPARAM(FALSE, 0));
			SendMessage(hOutput, WM_SETFONT, (WPARAM)hFont, MAKELPARAM(FALSE, 0));
			SendMessage(hBitWidth, WM_SETFONT, (WPARAM)hFont, MAKELPARAM(FALSE, 0));
			SendMessage(hAlwaysTop, WM_SETFONT, (WPARAM)hFont, MAKELPARAM(FALSE, 0));
			
			// set default focus on text input control
			SetFocus(hInput);
			
			break;
		}
		case WM_SIZE:
		{
			// x, y = 640, 480

			RECT rcClient;
			GetClientRect(hwnd, &rcClient);
			SetWindowPos(hOutput, NULL, scale(10), scale(50), rcClient.right - scale(20), rcClient.bottom - scale(100), SWP_NOZORDER);
			SetWindowPos(hInput, NULL, scale(10), scale(10), rcClient.right - scale(20), scale(30), SWP_NOZORDER);
			SetWindowPos(hAlwaysTop, NULL, rcClient.right - scale(170), rcClient.bottom - scale(40), scale(160), scale(30), SWP_NOZORDER);
			SetWindowPos(hBitWidth, NULL, scale(10), rcClient.bottom - scale(40), scale(100), scale(200), SWP_NOZORDER);
			break;
		}
		case WM_DPICHANGED:
		{
			g_dpi = HIWORD(wParam);
			RECT* suggested = (RECT*)lParam;
			SetWindowPos(hwnd, NULL, suggested->left, suggested->top,
				suggested->right - suggested->left, suggested->bottom - suggested->top,
				SWP_NOZORDER | SWP_NOACTIVATE);

			HFONT font = createScaledFont();
			SendMessage(hInput, WM_SETFONT, (WPARAM)font, MAKELPARAM(FALSE, 0));
			SendMessage(hOutput, WM_SETFONT, (WPARAM)font, MAKELPARAM(FALSE, 0));
			SendMessage(hBitWidth, WM_SETFONT, (WPARAM)font, MAKELPARAM(FALSE, 0));
			SendMessage(hAlwaysTop, WM_SETFONT, (WPARAM)font, MAKELPARAM(FALSE, 0));
			if (hFont)
				DeleteObject(hFont);
			hFont = font;
			break;
		}
		case WM_COMMAND:
		{
			if (lParam == (LPARAM)hInput && HIWORD(wParam) == EN_CHANGE)
			{
				updateOutput(hInput, hOutput, hBitWidth);
			}
			else if (lParam == (LPARAM)hBitWidth && HIWORD(wParam) == CBN_SELCHANGE)
			{
				updateOutput(hInput, hOutput, hBitWidth);
			}
			else if (HIWORD(wParam) == BN_CLICKED && LOWORD(wParam) == IDC_ALWAYSTOP_CHECKBOX)
			{

				RECT rect;
				GetWindowRect(hwnd, &rect);

				LRESULT chk = SendMessage((HWND)lParam, BM_GETCHECK, 0, 0);

				SetWindowPos(hwnd,
					chk == BST_CHECKED ? HWND_TOPMOST : HWND_NOTOPMOST,
					rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top,
					SWP_SHOWWINDOW);
			}
			break;
		}
		case WM_CTLCOLORSTATIC:
		{
			HDC hdc = (HDC)wParam;
			HWND hWnd = (HWND)lParam;
			if (hWnd == hAlwaysTop)
			{
				SetBkMode(hdc, TRANSPARENT);
				SetTextColor(hdc, RGB(0, 0, 0));
				return (LRESULT)hBrush;
			}
			break;
		}
		case WM_CLOSE:
			DestroyWindow(hwnd);
			break;
		case WM_DESTROY:
			PostQuitMessage(0);
			break;
		default:
			return DefWindowProc(hwnd, msg, wParam, lParam);
	}
	return 0;
}

int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE, LPSTR, int nCmdShow)
{

	// run unit test
#ifdef _DEBUG
	testHexCalc();
#endif

	WNDCLASSEX wc;
	HWND hwnd;
	MSG Msg;

	enableDpiAwareness();
	g_dpi = screenDpi();


	//Step 1: Registering the Window Class
	wc.cbSize = sizeof(WNDCLASSEX);
	wc.style = 0;
	wc.lpfnWndProc = WndProc;
	wc.cbClsExtra = 0;
	wc.cbWndExtra = 0;
	wc.hInstance = hInstance;
	wc.hIcon = LoadIcon(NULL, IDI_APPLICATION);
	wc.hCursor = LoadCursor(NULL, IDC_ARROW);
	wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
	wc.lpszMenuName = NULL;
	wc.lpszClassName = g_szClassName;
	wc.hIconSm = LoadIcon(NULL, IDI_APPLICATION);
	InitCommonControls();
	if (!RegisterClassEx(&wc))
	{
		MessageBox(NULL, "Window Registration Failed!", "Error!",
			MB_ICONEXCLAMATION | MB_OK);
		return 0;
	}

	// Step 2: Creating the Window
	hwnd = CreateWindowEx(
		WS_EX_CLIENTEDGE,
		g_szClassName,
		"WinHexCalc v0.3 - https://www.github.com/azlan/WinHexCalc",
		WS_OVERLAPPEDWINDOW,
		CW_USEDEFAULT, CW_USEDEFAULT, scale(630), scale(400),
		NULL, NULL, hInstance, NULL);

	if (hwnd == NULL)
	{
		MessageBox(NULL, "Window Creation Failed!", "Error!",
			MB_ICONEXCLAMATION | MB_OK);
		return 0;
	}

	ShowWindow(hwnd, nCmdShow);
	UpdateWindow(hwnd);

	// Step 3: The Message Loop
	while (GetMessage(&Msg, NULL, 0, 0) > 0)
	{
		TranslateMessage(&Msg);
		DispatchMessage(&Msg);
	}
	return Msg.wParam;
}
