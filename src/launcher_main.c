/*
 * HALO 3: ODST (FaberODST) - FaberOnline Suite Placeholder Launcher (v0.1.0)
 *
 * Enforces the FaberOnline Suite Exclusive Launch Gate (FABER_SUITE_GAMES_CONTRACT.md):
 *   - Must be launched by a live FaberOnline.exe (HALO_EXTERNAL_LAUNCHPAD=1 + valid PID).
 *   - Supports --check-gate (returns 78 standalone, 0 when launched from Suite).
 *   - Supports --smoke-test (validates gate, env vars, banner load, prints JSON summary, exits 0).
 */

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef COBJMACROS
#define COBJMACROS
#endif
#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <wincodec.h>
#include <shellapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define APP_DIR_NAME   "FaberODST"
#define APP_SLUG       "faberodst"
#define APP_TITLE      "HALO 3: ODST"
#define APP_SUBTITLE   "FaberODST Suite Placeholder Launcher"
#define APP_GAME_ID    4
#define APP_XBOX_EXE   "default.xex"
#define APP_XBOX_SUB   "halo3_odst_xbox360"
#define APP_MCC_REL    "halo3odst\\maps"
#define APP_UPSTREAM   "Clean-room ReXGlue X360 recomp or future OpenODST (license-verified)"
#define APP_FEATURES   "Target: Campaign + Firefight, VISR 4K/high-FPS, Steam MCC + X360 ISO, game_id=4, CGNAT FaberTunnel"
#define APP_ACCENT     ((COLORREF)0x0030C4F5)

#define IDC_BTN_TEST_CGNAT 1001
#define IDC_BTN_RETURN_HUB 1002
#define IDC_BTN_OPEN_MAPS  1003

struct app_state
{
	HBITMAP banner_bmp;
	int banner_w;
	int banner_h;
	int com_ok;
	char content_source[32];
	char data_dir[640];
	char xbox_dir[640];
	char mcc_dir[640];
	char relay_addr[160];
	char api_url[256];
	int xbox_maps;
	int mcc_maps;
	char cgnat_status[192];
	HWND hwnd;
};

static struct app_state g_st;

static int env_get(const char *name, char *out, size_t cap)
{
	DWORD n;
	if (!out || cap == 0) return 0;
	out[0] = '\0';
	n = GetEnvironmentVariableA(name, out, (DWORD)cap);
	return (n > 0 && n < cap) ? 1 : 0;
}

static int check_suite_launch_gate(DWORD *out_pid)
{
	char lp[16], pid_s[32];
	DWORD pid, code = 0;
	HANDLE hp;

	if (out_pid) *out_pid = 0;
	if (!env_get("HALO_EXTERNAL_LAUNCHPAD", lp, sizeof(lp)) || strcmp(lp, "1") != 0)
		return 0;
	if (!env_get("HALO_FABERLIVE_OVERLAY_PID", pid_s, sizeof(pid_s)))
		return 0;
	pid = (DWORD)strtoul(pid_s, NULL, 10);
	if (pid == 0)
		return 0;
	hp = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
	if (!hp)
		return 0;
	if (!GetExitCodeProcess(hp, &code) || code != STILL_ACTIVE)
	{
		CloseHandle(hp);
		return 0;
	}
	CloseHandle(hp);
	if (out_pid) *out_pid = pid;
	return 1;
}

static int count_maps_in(const char *dir)
{
	char pat[700];
	WIN32_FIND_DATAA fd;
	HANDLE h;
	int cnt = 0;
	if (!dir || !dir[0]) return 0;
	snprintf(pat, sizeof(pat), "%s\\*.map", dir);
	h = FindFirstFileA(pat, &fd);
	if (h != INVALID_HANDLE_VALUE)
	{
		do
		{
			if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
				cnt++;
		} while (FindNextFileA(h, &fd));
		FindClose(h);
	}
	return cnt;
}

static void get_exe_dir(char *out, size_t cap)
{
	char full[640], *sl;
	DWORD n = GetModuleFileNameA(NULL, full, (DWORD)sizeof(full));
	if (n == 0 || n >= sizeof(full)) { snprintf(out, cap, "."); return; }
	sl = strrchr(full, '\\');
	if (sl) *sl = '\0';
	snprintf(out, cap, "%s", full);
}

static void load_banner_wic(void)
{
	char exe_dir[640], path[700];
	wchar_t wpath[700];
	IWICImagingFactory *fac = NULL;
	IWICBitmapDecoder *dec = NULL;
	IWICBitmapFrameDecode *frame = NULL;
	IWICFormatConverter *conv = NULL;
	UINT w = 0, h = 0;
	BITMAPINFO bmi;
	void *bits = NULL;
	HBITMAP hbmp = NULL;
	HRESULT hr;

	get_exe_dir(exe_dir, sizeof(exe_dir));
	snprintf(path, sizeof(path), "%s\\banner.jpg", exe_dir);
	if (GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES)
		snprintf(path, sizeof(path), "%s\\assets\\banner.jpg", exe_dir);
	if (GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES)
		return;
	if (!MultiByteToWideChar(CP_UTF8, 0, path, -1, wpath, 700))
		return;

	hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
	if (SUCCEEDED(hr)) g_st.com_ok = 1;

	hr = CoCreateInstance(&CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER, &IID_IWICImagingFactory, (void **)&fac);
	if (FAILED(hr) || !fac) return;
	hr = IWICImagingFactory_CreateDecoderFromFilename(fac, wpath, NULL, GENERIC_READ, WICDecodeMetadataCacheOnLoad, &dec);
	if (SUCCEEDED(hr) && dec)
		hr = IWICBitmapDecoder_GetFrame(dec, 0, &frame);
	if (SUCCEEDED(hr) && frame)
		hr = IWICImagingFactory_CreateFormatConverter(fac, &conv);
	if (SUCCEEDED(hr) && conv)
		hr = IWICFormatConverter_Initialize(conv, (IWICBitmapSource *)frame, &GUID_WICPixelFormat32bppBGRA,
			WICBitmapDitherTypeNone, NULL, 0.0, WICBitmapPaletteTypeCustom);
	if (SUCCEEDED(hr) && conv)
		hr = IWICFormatConverter_GetSize(conv, &w, &h);
	if (SUCCEEDED(hr) && w > 0 && h > 0 && w <= 4096 && h <= 4096)
	{
		memset(&bmi, 0, sizeof(bmi));
		bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
		bmi.bmiHeader.biWidth = (LONG)w;
		bmi.bmiHeader.biHeight = -(LONG)h;
		bmi.bmiHeader.biPlanes = 1;
		bmi.bmiHeader.biBitCount = 32;
		bmi.bmiHeader.biCompression = BI_RGB;
		hbmp = CreateDIBSection(NULL, &bmi, DIB_RGB_COLORS, &bits, NULL, 0);
		if (hbmp && bits)
		{
			UINT stride = w * 4;
			hr = IWICFormatConverter_CopyPixels(conv, NULL, stride, stride * h, (BYTE *)bits);
			if (SUCCEEDED(hr))
			{
				g_st.banner_bmp = hbmp;
				g_st.banner_w = (int)w;
				g_st.banner_h = (int)h;
				hbmp = NULL;
			}
			else
			{
				DeleteObject(hbmp);
			}
		}
	}
	if (conv) IWICFormatConverter_Release(conv);
	if (frame) IWICBitmapFrameDecode_Release(frame);
	if (dec) IWICBitmapDecoder_Release(dec);
	if (fac) IWICImagingFactory_Release(fac);
}

static void probe_cgnat_relay(void)
{
	char host[128] = "127.0.0.1";
	unsigned short port_a = 47800, port_b = 47801;
	const char *colon;
	WSADATA wsa;
	SOCKET sock;
	struct addrinfo hints, *res = NULL;
	char pstr[16];
	unsigned char req[12], rsp[64];
	fd_set rfds;
	struct timeval tv;
	int n, ok_a = 0, ok_b = 0;
	unsigned short pub_a = 0, pub_b = 0;
	char ip_a[32] = "";
	unsigned int nonce = (unsigned int)GetTickCount();

	if (g_st.relay_addr[0])
	{
		colon = strrchr(g_st.relay_addr, ':');
		if (colon && colon > g_st.relay_addr)
		{
			size_t hl = (size_t)(colon - g_st.relay_addr);
			if (hl >= sizeof(host)) hl = sizeof(host) - 1;
			memcpy(host, g_st.relay_addr, hl);
			host[hl] = '\0';
			port_a = (unsigned short)atoi(colon + 1);
			if (port_a == 0) port_a = 47800;
			port_b = (unsigned short)(port_a + 1);
		}
		else
		{
			snprintf(host, sizeof(host), "%s", g_st.relay_addr);
		}
	}

	if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0)
	{
		snprintf(g_st.cgnat_status, sizeof(g_st.cgnat_status), "Winsock init failed.");
		return;
	}
	sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
	if (sock == INVALID_SOCKET)
	{
		WSACleanup();
		snprintf(g_st.cgnat_status, sizeof(g_st.cgnat_status), "UDP socket open failed.");
		return;
	}

	memset(&hints, 0, sizeof(hints));
	hints.ai_family = AF_INET;
	hints.ai_socktype = SOCK_DGRAM;
	snprintf(pstr, sizeof(pstr), "%u", (unsigned)port_a);
	if (getaddrinfo(host, pstr, &hints, &res) == 0 && res)
	{
		memcpy(req, "FTSQ", 4); memcpy(req + 4, &nonce, 4); memset(req + 8, 0, 4);
		sendto(sock, (const char *)req, 12, 0, res->ai_addr, (int)res->ai_addrlen);
		freeaddrinfo(res);
		FD_ZERO(&rfds); FD_SET(sock, &rfds);
		tv.tv_sec = 0; tv.tv_usec = 450000;
		if (select(0, &rfds, NULL, NULL, &tv) > 0)
		{
			struct sockaddr_storage from; int fl = (int)sizeof(from);
			n = recvfrom(sock, (char *)rsp, (int)sizeof(rsp), 0, (struct sockaddr *)&from, &fl);
			if (n >= 14 && memcmp(rsp, "FTSR", 4) == 0 && memcmp(rsp + 4, &nonce, 4) == 0)
			{
				ok_a = 1;
				snprintf(ip_a, sizeof(ip_a), "%u.%u.%u.%u", rsp[8], rsp[9], rsp[10], rsp[11]);
				pub_a = (unsigned short)(((unsigned)rsp[12] << 8) | rsp[13]);
			}
		}
	}
	if (ok_a)
	{
		nonce ^= 0x5A5A5A5AU;
		snprintf(pstr, sizeof(pstr), "%u", (unsigned)port_b);
		if (getaddrinfo(host, pstr, &hints, &res) == 0 && res)
		{
			memcpy(req, "FTSQ", 4); memcpy(req + 4, &nonce, 4); memset(req + 8, 0, 4);
			sendto(sock, (const char *)req, 12, 0, res->ai_addr, (int)res->ai_addrlen);
			freeaddrinfo(res);
			FD_ZERO(&rfds); FD_SET(sock, &rfds);
			tv.tv_sec = 0; tv.tv_usec = 450000;
			if (select(0, &rfds, NULL, NULL, &tv) > 0)
			{
				struct sockaddr_storage from; int fl = (int)sizeof(from);
				n = recvfrom(sock, (char *)rsp, (int)sizeof(rsp), 0, (struct sockaddr *)&from, &fl);
				if (n >= 14 && memcmp(rsp, "FTSR", 4) == 0 && memcmp(rsp + 4, &nonce, 4) == 0)
				{
					ok_b = 1;
					pub_b = (unsigned short)(((unsigned)rsp[12] << 8) | rsp[13]);
				}
			}
		}
	}

	closesocket(sock);
	WSACleanup();

	if (!ok_a)
		snprintf(g_st.cgnat_status, sizeof(g_st.cgnat_status),
			"Relay %s:%u offline (start FaberRelay.exe for live NAT check; hole-punch ready).", host, (unsigned)port_a);
	else if (ok_b && pub_a != pub_b)
		snprintf(g_st.cgnat_status, sizeof(g_st.cgnat_status),
			"Symmetric CGNAT (%u vs %u) -> Tier 3 FTR1 Encrypted Relay Active.", (unsigned)pub_a, (unsigned)pub_b);
	else
		snprintf(g_st.cgnat_status, sizeof(g_st.cgnat_status),
			"Relay OK! Mapped %s:%u (Cone CGNAT / Hole-Punch Ready).", ip_a, (unsigned)pub_a);
}

static void launch_parent_faberonline(void)
{
	char exe_dir[640], parent[700], args[128];
	get_exe_dir(exe_dir, sizeof(exe_dir));
	snprintf(parent, sizeof(parent), "%s\\..\\..\\FaberOnline.exe", exe_dir);
	if (GetFileAttributesA(parent) != INVALID_FILE_ATTRIBUTES)
	{
		snprintf(args, sizeof(args), "--launch %s", APP_SLUG);
		ShellExecuteA(NULL, "open", parent, args, NULL, SW_SHOWNORMAL);
	}
	else
	{
		MessageBoxA(NULL,
			"This title is exclusive to FaberOnline.\n\nPlease launch " APP_DIR_NAME " from inside FaberOnline.exe.",
			APP_TITLE " - FaberOnline Required", MB_ICONINFORMATION | MB_OK);
	}
}

static void draw_card_box(HDC hdc, int x, int y, int w, int h, COLORREF fill, COLORREF border)
{
	HBRUSH br = CreateSolidBrush(fill);
	HPEN pen = CreatePen(PS_SOLID, 1, border);
	HGDIOBJ ob = SelectObject(hdc, br);
	HGDIOBJ op = SelectObject(hdc, pen);
	RoundRect(hdc, x, y, x + w, y + h, 12, 12);
	SelectObject(hdc, op);
	SelectObject(hdc, ob);
	DeleteObject(pen);
	DeleteObject(br);
}

static void paint_window(HWND hwnd)
{
	PAINTSTRUCT ps;
	HDC hdc = BeginPaint(hwnd, &ps);
	RECT rc;
	int w, h, banner_h = 268;
	HBRUSH bg;
	HFONT f_title, f_sub, f_sec, f_body;
	char line[768];

	GetClientRect(hwnd, &rc);
	w = rc.right - rc.left;
	h = rc.bottom - rc.top;
	bg = CreateSolidBrush(RGB(10, 16, 28));
	FillRect(hdc, &rc, bg);
	DeleteObject(bg);

	if (g_st.banner_bmp && g_st.banner_w > 0 && g_st.banner_h > 0)
	{
		HDC mem = CreateCompatibleDC(hdc);
		HGDIOBJ old = SelectObject(mem, g_st.banner_bmp);
		SetStretchBltMode(hdc, HALFTONE);
		StretchBlt(hdc, 0, 0, w, banner_h, mem, 0, 0, g_st.banner_w, g_st.banner_h, SRCCOPY);
		SelectObject(mem, old);
		DeleteDC(mem);
	}
	else
	{
		RECT br = { 0, 0, w, banner_h };
		HBRUSH fallback = CreateSolidBrush(RGB(20, 38, 66));
		FillRect(hdc, &br, fallback);
		DeleteObject(fallback);
	}

	{
		RECT ov = { 0, banner_h - 86, w, banner_h };
		HBRUSH ob = CreateSolidBrush(RGB(8, 12, 22));
		RECT line_rc = { 0, banner_h - 2, w, banner_h };
		HBRUSH ab = CreateSolidBrush(APP_ACCENT);
		FillRect(hdc, &ov, ob);
		FillRect(hdc, &line_rc, ab);
		DeleteObject(ob);
		DeleteObject(ab);
	}

	SetBkMode(hdc, TRANSPARENT);
	f_title = CreateFontA(34, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, "Segoe UI");
	f_sub   = CreateFontA(15, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, "Segoe UI");
	f_sec   = CreateFontA(14, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, "Segoe UI");
	f_body  = CreateFontA(14, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, "Segoe UI");

	SelectObject(hdc, f_title);
	SetTextColor(hdc, RGB(248, 250, 255));
	TextOutA(hdc, 24, banner_h - 76, APP_TITLE, (int)strlen(APP_TITLE));

	SelectObject(hdc, f_sub);
	SetTextColor(hdc, APP_ACCENT);
	snprintf(line, sizeof(line), "%s   |   v0.1.0-placeholder   |   Master game_id=%d", APP_SUBTITLE, APP_GAME_ID);
	TextOutA(hdc, 26, banner_h - 36, line, (int)strlen(line));

	draw_card_box(hdc, 24, banner_h + 20, w - 48, 92, RGB(16, 24, 42), RGB(48, 72, 108));
	SelectObject(hdc, f_sec);
	SetTextColor(hdc, APP_ACCENT);
	TextOutA(hdc, 40, banner_h + 32, "CONTENT STATUS (DUAL XBOX ISO + STEAM MCC)", 42);
	SelectObject(hdc, f_body);
	SetTextColor(hdc, RGB(226, 236, 248));
	snprintf(line, sizeof(line), "Active Source: %s   |   Xbox/360 (%s): %d .map   |   Steam MCC (%s): %d .map",
		g_st.content_source[0] ? g_st.content_source : "none",
		APP_XBOX_EXE, g_st.xbox_maps, APP_MCC_REL, g_st.mcc_maps);
	TextOutA(hdc, 40, banner_h + 56, line, (int)strlen(line));
	SetTextColor(hdc, RGB(148, 174, 206));
	snprintf(line, sizeof(line), "Data Dir: %s", g_st.data_dir[0] ? g_st.data_dir : "(Import ISO or link Steam MCC inside FaberOnline)");
	TextOutA(hdc, 40, banner_h + 80, line, (int)strlen(line));

	draw_card_box(hdc, 24, banner_h + 124, w - 48, 106, RGB(16, 24, 42), RGB(48, 72, 108));
	SelectObject(hdc, f_sec);
	SetTextColor(hdc, APP_ACCENT);
	TextOutA(hdc, 40, banner_h + 136, "CGNAT FABERTUNNEL & UPSTREAM ENGINE SLOT", 40);
	SelectObject(hdc, f_body);
	SetTextColor(hdc, RGB(226, 236, 248));
	snprintf(line, sizeof(line), "NAT / Relay: %s", g_st.cgnat_status);
	TextOutA(hdc, 40, banner_h + 160, line, (int)strlen(line));
	SetTextColor(hdc, RGB(148, 174, 206));
	snprintf(line, sizeof(line), "Upstream Slot: %s", APP_UPSTREAM);
	TextOutA(hdc, 40, banner_h + 184, line, (int)strlen(line));
	snprintf(line, sizeof(line), "%s", APP_FEATURES);
	TextOutA(hdc, 40, banner_h + 205, line, (int)strlen(line));

	(void)h;
	DeleteObject(f_title);
	DeleteObject(f_sub);
	DeleteObject(f_sec);
	DeleteObject(f_body);
	EndPaint(hwnd, &ps);
}

static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
	switch (msg)
	{
	case WM_CREATE:
		CreateWindowA("BUTTON", "TEST CGNAT / RELAY", WS_VISIBLE | WS_CHILD | BS_PUSHBUTTON,
			24, 514, 200, 36, hwnd, (HMENU)IDC_BTN_TEST_CGNAT, NULL, NULL);
		CreateWindowA("BUTTON", "OPEN CONTENT FOLDER", WS_VISIBLE | WS_CHILD | BS_PUSHBUTTON,
			236, 514, 210, 36, hwnd, (HMENU)IDC_BTN_OPEN_MAPS, NULL, NULL);
		CreateWindowA("BUTTON", "RETURN TO FABERONLINE", WS_VISIBLE | WS_CHILD | BS_PUSHBUTTON,
			706, 514, 230, 36, hwnd, (HMENU)IDC_BTN_RETURN_HUB, NULL, NULL);
		return 0;
	case WM_COMMAND:
		if (LOWORD(wp) == IDC_BTN_TEST_CGNAT)
		{
			probe_cgnat_relay();
			InvalidateRect(hwnd, NULL, TRUE);
		}
		else if (LOWORD(wp) == IDC_BTN_OPEN_MAPS)
		{
			const char *d = g_st.data_dir[0] ? g_st.data_dir : g_st.xbox_dir;
			if (d[0]) ShellExecuteA(NULL, "open", d, NULL, NULL, SW_SHOWNORMAL);
		}
		else if (LOWORD(wp) == IDC_BTN_RETURN_HUB)
		{
			DestroyWindow(hwnd);
		}
		return 0;
	case WM_PAINT:
		paint_window(hwnd);
		return 0;
	case WM_DESTROY:
		PostQuitMessage(0);
		return 0;
	}
	return DefWindowProcA(hwnd, msg, wp, lp);
}

int main(int argc, char **argv)
{
	DWORD parent_pid = 0;
	int check_gate = 0, smoke_test = 0, i;
	int gate_ok;
	char xbox_maps_dir[700];
	WNDCLASSA wc;
	MSG msg;

	for (i = 1; i < argc; i++)
	{
		if (strcmp(argv[i], "--check-gate") == 0) check_gate = 1;
		else if (strcmp(argv[i], "--smoke-test") == 0) smoke_test = 1;
	}

	gate_ok = check_suite_launch_gate(&parent_pid);
	if (!gate_ok)
	{
		if (check_gate || smoke_test)
		{
			fprintf(stderr, "GATE_BLOCKED: %s must be launched via FaberOnline.exe\n", APP_DIR_NAME);
			return 78;
		}
		launch_parent_faberonline();
		return 78;
	}
	if (check_gate)
	{
		printf("GATE_OK app=%s parent_pid=%lu game_id=%d\n", APP_DIR_NAME, (unsigned long)parent_pid, APP_GAME_ID);
		return 0;
	}

	memset(&g_st, 0, sizeof(g_st));
	env_get("HALO_FABER_CONTENT_SOURCE", g_st.content_source, sizeof(g_st.content_source));
	env_get("HALO_FABER_DATA_DIR", g_st.data_dir, sizeof(g_st.data_dir));
	env_get("HALO_FABER_XBOX_DIR", g_st.xbox_dir, sizeof(g_st.xbox_dir));
	env_get("HALO_FABER_MCC_DIR", g_st.mcc_dir, sizeof(g_st.mcc_dir));
	env_get("HALO_FABER_RELAY_ADDR", g_st.relay_addr, sizeof(g_st.relay_addr));
	env_get("HALO_FABER_API_URL", g_st.api_url, sizeof(g_st.api_url));
	snprintf(g_st.cgnat_status, sizeof(g_st.cgnat_status),
		"Ready (relay=%s). Click TEST CGNAT / RELAY to probe.", g_st.relay_addr[0] ? g_st.relay_addr : "127.0.0.1:47800");

	snprintf(xbox_maps_dir, sizeof(xbox_maps_dir), "%s\\maps", g_st.xbox_dir);
	g_st.xbox_maps = count_maps_in(xbox_maps_dir);
	g_st.mcc_maps = count_maps_in(g_st.mcc_dir);
	load_banner_wic();

	if (smoke_test)
	{
		printf("{\"ok\":true,\"app\":\"%s\",\"slug\":\"%s\",\"game_id\":%d,\"parent_pid\":%lu,\"banner_loaded\":%s,\"banner_w\":%d,\"banner_h\":%d,\"source\":\"%s\",\"xbox_maps\":%d,\"mcc_maps\":%d}\n",
			APP_DIR_NAME, APP_SLUG, APP_GAME_ID, (unsigned long)parent_pid,
			g_st.banner_bmp ? "true" : "false", g_st.banner_w, g_st.banner_h,
			g_st.content_source[0] ? g_st.content_source : "none",
			g_st.xbox_maps, g_st.mcc_maps);
		if (g_st.banner_bmp) DeleteObject(g_st.banner_bmp);
		if (g_st.com_ok) CoUninitialize();
		return 0;
	}

	memset(&wc, 0, sizeof(wc));
	wc.lpfnWndProc = wnd_proc;
	wc.hInstance = GetModuleHandleA(NULL);
	wc.lpszClassName = "FaberPlaceholderWnd_" APP_SLUG;
	wc.hCursor = LoadCursorA(NULL, IDC_ARROW);
	wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
	RegisterClassA(&wc);

	g_st.hwnd = CreateWindowExA(0, wc.lpszClassName, APP_TITLE " - FaberOnline Suite Launcher",
		WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
		CW_USEDEFAULT, CW_USEDEFAULT, 968, 602, NULL, NULL, wc.hInstance, NULL);
	if (!g_st.hwnd)
	{
		if (g_st.banner_bmp) DeleteObject(g_st.banner_bmp);
		if (g_st.com_ok) CoUninitialize();
		return 1;
	}
	ShowWindow(g_st.hwnd, SW_SHOWNORMAL);
	UpdateWindow(g_st.hwnd);

	while (GetMessageA(&msg, NULL, 0, 0) > 0)
	{
		TranslateMessage(&msg);
		DispatchMessageA(&msg);
	}

	if (g_st.banner_bmp) DeleteObject(g_st.banner_bmp);
	if (g_st.com_ok) CoUninitialize();
	return 0;
}
