/*
 * HALO 3: ODST (FaberODST) - FaberOnline Suite Native PC Port Wrapper (v0.4.1)
 *
 * Enforces the FaberOnline Suite Exclusive Launch Gate (FABER_SUITE_GAMES_CONTRACT.md):
 *   - Must be launched by a live FaberOnline.exe (HALO_EXTERNAL_LAUNCHPAD=1 + valid PID).
 *   - Supports --check-gate (returns 78 standalone, 0 when launched from Suite).
 *   - Supports --smoke-test (validates gate, env vars, banner, engine exe, shader pack, Lite64 DLL, JSON summary).
 *   - Supports --no-exec (opens launcher UI even when engine + disc assets are ready).
 *   - Bridges FaberOnline identity, cosmetics, suite_hubs.ini, 1,000 G sync & [Alt+F1] Hub overlay
 *     into the native 64-bit Vulkan Halo 3: ODST engine (odst_probe.exe, summers-aaron/halo-3-odst).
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
#include <winhttp.h>
#include <wincodec.h>
#include <shellapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define APP_DIR_NAME     "FaberODST"
#define APP_SLUG         "faberodst"
#define APP_TITLE        "HALO 3: ODST"
#define APP_SUBTITLE     "FaberODST - Native Halo 3: ODST PC Port (Vulkan)"
#define APP_VERSION      "0.10.10"
#define APP_BLAM_TITLE_ID "4D530877"
#define APP_ENGINE_NAME  "odst-native-vulkan"
#define APP_ENGINE_EXE   "odst_probe.exe"
#define APP_SHADER_PACK  "odst_shaders_performance.pack"
#define APP_XENOS_PACK   "odst_shaders_xenos.pack"
#define APP_GAME_ID      4
#define APP_XBOX_EXE     "default.xex"
#define APP_XBOX_SUB     "halo3_odst_xbox360"
#define APP_MCC_REL      "halo3odst\\maps"
#define APP_UPSTREAM     "summers-aaron/halo-3-odst (v0.3.3, native x64 C++ Vulkan decomp, isolated)"
#define APP_FEATURES     "4K/high-FPS Vulkan, Campaign + Firefight, VISR, 1,000G sync, [Alt+F1] Hub overlay"
#define APP_ACCENT       ((COLORREF)0x0030C4F5)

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
	char saves_dir[640];
	char relay_addr[160];
	char api_url[256];
	char blam_live_url[256];
	int xbox_maps;
	int mcc_maps;
	int engine_exe_ready;
	int shader_pack_ready;
	int xenos_pack_ready;
	int xbox360_mode;
	char x360_res[16];
	int lite64_ready;
	int xbox_xex_ready;
	char engine_exe_path[700];
	char shader_pack_path[700];
	char xenos_pack_path[700];
	char game_data_dir[700];
	char faber_gamertag[40];
	char engine_gamertag[16];
	char player_id[40];
	char xuid_hex[20];
	char identity_file[640];
	char cosmetics_file[640];
	char hubs_file[640];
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

static int file_exists_a(const char *path)
{
	DWORD attr;
	if (!path || !path[0]) return 0;
	attr = GetFileAttributesA(path);
	return (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY)) ? 1 : 0;
}

static int check_suite_launch_gate(DWORD *out_pid)
{
	char lp[16], pid_s[32];
	DWORD pid, code = 0;
	HANDLE hp;

	if (out_pid) *out_pid = 0;
	if (!env_get("HALO_EXTERNAL_LAUNCHPAD", lp, sizeof(lp)) || strcmp(lp, "1") != 0)
		return 0;
	if (!env_get("HALO_SUITE_LAUNCH_PID", pid_s, sizeof(pid_s)) &&
		!env_get("HALO_FABERLIVE_OVERLAY_PID", pid_s, sizeof(pid_s)))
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

static void resolve_sibling_file(const char *base_file, const char *sibling_name, char *out, size_t cap)
{
	const char *sl_bs, *sl_fs, *sl;
	size_t dlen;
	if (!out || cap == 0) return;
	out[0] = '\0';
	if (!base_file || !base_file[0] || !sibling_name || !sibling_name[0]) return;
	sl_bs = strrchr(base_file, '\\');
	sl_fs = strrchr(base_file, '/');
	sl = sl_bs;
	if (sl_fs && (!sl || sl_fs > sl)) sl = sl_fs;
	if (!sl) return;
	dlen = (size_t)(sl - base_file);
	if (dlen + 1 + strlen(sibling_name) + 1 >= cap) return;
	memcpy(out, base_file, dlen);
	out[dlen] = '\\';
	snprintf(out + dlen + 1, cap - dlen - 1, "%s", sibling_name);
}

static void sanitize_gamertag(const char *src, char *out, size_t cap)
{
	size_t oi = 0, i;
	if (!out || cap == 0) return;
	out[0] = '\0';
	if (src)
	{
		for (i = 0; src[i] && oi + 1 < cap && oi < 15; i++)
		{
			unsigned char c = (unsigned char)src[i];
			if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
				(c >= '0' && c <= '9') || (c == ' ' && oi > 0))
			{
				out[oi++] = (char)c;
			}
		}
		while (oi > 0 && out[oi - 1] == ' ') oi--;
	}
	if (oi == 0)
	{
		snprintf(out, cap, "Rookie");
		return;
	}
	out[oi] = '\0';
}

static void derive_xuid_from_player_id(const char *player_id, char out_hex[20])
{
	unsigned long long h = 0xCBF29CE484222325ULL;
	size_t i;
	if (!out_hex) return;
	out_hex[0] = '\0';
	if (!player_id || !player_id[0]) return;
	for (i = 0; player_id[i]; i++)
	{
		unsigned char c = (unsigned char)player_id[i];
		if (c >= 'a' && c <= 'z') c = (unsigned char)(c - 'a' + 'A');
		h ^= (unsigned long long)c;
		h *= 0x100000001B3ULL;
	}
	h = 0x0009000000000000ULL | (h & 0x0000FFFFFFFFFFFFULL);
	snprintf(out_hex, 20, "%016llX", h);
}

static void load_faber_bridge_env(void)
{
	FILE *fp;
	char line[256];
	size_t i, n;

	env_get("HALO_FABER_GAMERTAG", g_st.faber_gamertag, sizeof(g_st.faber_gamertag));
	env_get("HALO_FABER_IDENTITY_FILE", g_st.identity_file, sizeof(g_st.identity_file));
	env_get("HALO_FABER_COSMETICS_FILE", g_st.cosmetics_file, sizeof(g_st.cosmetics_file));
	env_get("HALO_FABER_HUBS_FILE", g_st.hubs_file, sizeof(g_st.hubs_file));

	if (g_st.identity_file[0])
	{
		fp = fopen(g_st.identity_file, "r");
		if (fp)
		{
			if (fgets(line, (int)sizeof(line), fp))
			{
				char *colon = strchr(line, ':');
				if (colon) *colon = '\0';
				n = strlen(line);
				while (n > 0 && (line[n - 1] == '\r' || line[n - 1] == '\n' || line[n - 1] == ' ' || line[n - 1] == '\t'))
					line[--n] = '\0';
				for (i = 0; line[i] && i + 1 < sizeof(g_st.player_id); i++)
				{
					unsigned char c = (unsigned char)line[i];
					if (c >= 'a' && c <= 'z') c = (unsigned char)(c - 'a' + 'A');
					g_st.player_id[i] = (char)c;
				}
				g_st.player_id[i] = '\0';
			}
			fclose(fp);
		}
		if (!g_st.cosmetics_file[0])
			resolve_sibling_file(g_st.identity_file, "faberce_cosmetics.txt", g_st.cosmetics_file, sizeof(g_st.cosmetics_file));
		if (!g_st.hubs_file[0])
			resolve_sibling_file(g_st.identity_file, "suite_hubs.ini", g_st.hubs_file, sizeof(g_st.hubs_file));
	}

	if (g_st.player_id[0])
		derive_xuid_from_player_id(g_st.player_id, g_st.xuid_hex);
	if (g_st.faber_gamertag[0])
		sanitize_gamertag(g_st.faber_gamertag, g_st.engine_gamertag, sizeof(g_st.engine_gamertag));
}

static int check_lite64_present(const char *exe_dir)
{
	char local_app[512], path[700];
	if (env_get("LOCALAPPDATA", local_app, sizeof(local_app)))
	{
		snprintf(path, sizeof(path), "%s\\FaberOnline\\runtime\\FaberOnlineLite64.dll", local_app);
		if (file_exists_a(path))
			return 1;
	}
	snprintf(path, sizeof(path), "%s\\FaberOnlineLite64.dll", exe_dir);
	return file_exists_a(path);
}

static void resolve_engine_paths(const char *exe_dir)
{
	char cand[700], xex[760], maps_dir[760];
	snprintf(g_st.engine_exe_path, sizeof(g_st.engine_exe_path), "%s\\" APP_ENGINE_EXE, exe_dir);
	g_st.engine_exe_ready = file_exists_a(g_st.engine_exe_path);

	snprintf(g_st.shader_pack_path, sizeof(g_st.shader_pack_path), "%s\\" APP_SHADER_PACK, exe_dir);
	g_st.shader_pack_ready = file_exists_a(g_st.shader_pack_path);

	g_st.lite64_ready = check_lite64_present(exe_dir);

	if (!env_get("HALO_FABER_SAVES_DIR", g_st.saves_dir, sizeof(g_st.saves_dir)))
		snprintf(g_st.saves_dir, sizeof(g_st.saves_dir), "%s\\saves", exe_dir);
	CreateDirectoryA(g_st.saves_dir, NULL);
	if (g_st.xbox360_mode)
	{
		char xdir[700];
		snprintf(xdir, sizeof(xdir), "%s\\xbox360", g_st.saves_dir);
		CreateDirectoryA(xdir, NULL);
		snprintf(g_st.saves_dir, sizeof(g_st.saves_dir), "%s", xdir);
		snprintf(g_st.xenos_pack_path, sizeof(g_st.xenos_pack_path), "%s\\" APP_XENOS_PACK, g_st.saves_dir);
		g_st.xenos_pack_ready = file_exists_a(g_st.xenos_pack_path);
	}
	else
	{
		snprintf(g_st.xenos_pack_path, sizeof(g_st.xenos_pack_path), "%s\\xbox360\\" APP_XENOS_PACK, g_st.saves_dir);
		g_st.xenos_pack_ready = file_exists_a(g_st.xenos_pack_path);
	}

	g_st.game_data_dir[0] = '\0';
	{
		const char *cands[3];
		int ci;
		snprintf(cand, sizeof(cand), "%s\\..\\..\\GAME MAPS\\" APP_XBOX_SUB, exe_dir);
		cands[0] = g_st.xbox_dir;
		cands[1] = g_st.data_dir;
		cands[2] = cand;
		for (ci = 0; ci < 3; ci++)
		{
			if (!cands[ci] || !cands[ci][0]) continue;
			snprintf(xex, sizeof(xex), "%s\\" APP_XBOX_EXE, cands[ci]);
			snprintf(maps_dir, sizeof(maps_dir), "%s\\maps", cands[ci]);
			if (file_exists_a(xex) || count_maps_in(maps_dir) > 0)
			{
				snprintf(g_st.game_data_dir, sizeof(g_st.game_data_dir), "%s", cands[ci]);
				break;
			}
		}
	}
	g_st.xbox_xex_ready = g_st.game_data_dir[0] ? 1 : 0;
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

static int ensure_xenos_shader_pack(const char *exe_dir)
{
	char xex2pe_exe[700], sp_exe[700], xex_in[760], pe_out[760], maps_dir[760], work_dir[760];
	char cmd[2200];
	STARTUPINFOA si;
	PROCESS_INFORMATION pi;
	DWORD ec = 1;

	if (!g_st.xbox360_mode)
		return 0;
	if (file_exists_a(g_st.xenos_pack_path))
	{
		g_st.xenos_pack_ready = 1;
		return 1;
	}
	snprintf(xex2pe_exe, sizeof(xex2pe_exe), "%s\\xex2pe.exe", exe_dir);
	snprintf(sp_exe, sizeof(sp_exe), "%s\\shaderpack.exe", exe_dir);
	snprintf(xex_in, sizeof(xex_in), "%s\\" APP_XBOX_EXE, g_st.game_data_dir);
	snprintf(maps_dir, sizeof(maps_dir), "%s\\maps", g_st.game_data_dir);
	if (!file_exists_a(xex2pe_exe) || !file_exists_a(sp_exe) || !file_exists_a(xex_in))
		return 0;

	snprintf(work_dir, sizeof(work_dir), "%s\\xenos_work", g_st.saves_dir);
	CreateDirectoryA(work_dir, NULL);
	snprintf(pe_out, sizeof(pe_out), "%s\\default.pe", work_dir);

	if (!file_exists_a(pe_out))
	{
		memset(&si, 0, sizeof(si)); si.cb = sizeof(si);
		memset(&pi, 0, sizeof(pi));
		snprintf(cmd, sizeof(cmd), "\"%s\" \"%s\" \"%s\"", xex2pe_exe, xex_in, pe_out);
		if (!CreateProcessA(xex2pe_exe, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, exe_dir, &si, &pi))
			return 0;
		WaitForSingleObject(pi.hProcess, 120000);
		GetExitCodeProcess(pi.hProcess, &ec);
		CloseHandle(pi.hThread);
		CloseHandle(pi.hProcess);
		if (ec != 0 || !file_exists_a(pe_out))
			return 0;
	}

	memset(&si, 0, sizeof(si)); si.cb = sizeof(si);
	memset(&pi, 0, sizeof(pi));
	snprintf(cmd, sizeof(cmd), "\"%s\" --all --maps-dir \"%s\" --executable \"%s\" --work \"%s\" --out \"%s\" --xenos --xenos-abi 5",
		sp_exe, maps_dir, pe_out, work_dir, g_st.xenos_pack_path);
	if (!CreateProcessA(sp_exe, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, exe_dir, &si, &pi))
		return 0;
	WaitForSingleObject(pi.hProcess, 300000);
	GetExitCodeProcess(pi.hProcess, &ec);
	CloseHandle(pi.hThread);
	CloseHandle(pi.hProcess);
	g_st.xenos_pack_ready = (ec == 0 && file_exists_a(g_st.xenos_pack_path)) ? 1 : 0;
	return g_st.xenos_pack_ready;
}

static void ensure_pc_hd_ini_defaults(const char *config_path)
{
	int sw = GetSystemMetrics(SM_CXSCREEN);
	int sh = GetSystemMetrics(SM_CYSCREEN);
	char res_str[32], buf[16384];
	FILE *fp;
	size_t n;

	if (sw < 640 || sh < 480) { sw = 1920; sh = 1080; }
	snprintf(res_str, sizeof(res_str), "%dx%d", sw, sh);

	fp = fopen(config_path, "rb");
	if (!fp)
	{
		fp = fopen(config_path, "wb");
		if (fp)
		{
			fprintf(fp,
				"[display]\r\n"
				"window_mode = borderless\r\n"
				"aspect_ratio = auto\r\n"
				"resolution = %s\r\n"
				"fps_cap = 120\r\n"
				"vsync = 0\r\n"
				"hd_text = 1\r\n"
				"\r\n"
				"[network]\r\n"
				"lan = 1\r\n",
				res_str);
			fclose(fp);
		}
		return;
	}
	n = fread(buf, 1, sizeof(buf) - 1, fp);
	fclose(fp);
	buf[n] = '\0';

	if (strstr(buf, "resolution = native") || strstr(buf, "resolution=native") ||
		strstr(buf, "hd_text = 0") || strstr(buf, "hd_text=0") || !strstr(buf, "hd_text"))
	{
		char out[18432];
		size_t oi = 0;
		char *p = buf;
		int saw_hd = 0;
		out[0] = '\0';
		while (*p && oi + 128 < sizeof(out))
		{
			char *nl = strchr(p, '\n');
			size_t len = nl ? (size_t)(nl - p) : strlen(p);
			char line[512];
			if (len >= sizeof(line)) len = sizeof(line) - 1;
			memcpy(line, p, len);
			line[len] = '\0';
			while (len > 0 && (line[len - 1] == '\r' || line[len - 1] == ' ' || line[len - 1] == '\t'))
				line[--len] = '\0';
			if (_stricmp(line, "resolution = native") == 0 || _stricmp(line, "resolution=native") == 0)
				oi += (size_t)snprintf(out + oi, sizeof(out) - oi, "resolution = %s\r\n", res_str);
			else if (_stricmp(line, "hd_text = 0") == 0 || _stricmp(line, "hd_text=0") == 0)
			{
				oi += (size_t)snprintf(out + oi, sizeof(out) - oi, "hd_text = 1\r\n");
				saw_hd = 1;
			}
			else
			{
				if (_strnicmp(line, "hd_text", 7) == 0) saw_hd = 1;
				oi += (size_t)snprintf(out + oi, sizeof(out) - oi, "%s\r\n", line);
			}
			if (!nl) break;
			p = nl + 1;
		}
		if (!saw_hd && oi + 32 < sizeof(out))
			oi += (size_t)snprintf(out + oi, sizeof(out) - oi, "hd_text = 1\r\n");
		fp = fopen(config_path, "wb");
		if (fp)
		{
			fwrite(out, 1, oi, fp);
			fclose(fp);
		}
	}
}

static int launch_real_engine(const char *exe_dir)
{
	char cmdline[1024], tmp[64];
	char profiles_dir[700], config_path[700], live_acct[700];
	char logs_dir[700], log_path[760];
	SECURITY_ATTRIBUTES sa;
	HANDLE hlog = INVALID_HANDLE_VALUE;
	STARTUPINFOA si;
	PROCESS_INFORMATION pi;
	DWORD exit_code = 0;
	BOOL inherit = FALSE;
	DWORD cflags = 0;

	CreateDirectoryA(g_st.saves_dir, NULL);
	snprintf(profiles_dir, sizeof(profiles_dir), "%s\\profiles", g_st.saves_dir);
	CreateDirectoryA(profiles_dir, NULL);
	snprintf(config_path, sizeof(config_path), "%s\\halo3_odst.ini", g_st.saves_dir);
	snprintf(live_acct, sizeof(live_acct), "%s\\live_account.json", g_st.saves_dir);
	snprintf(logs_dir, sizeof(logs_dir), "%s\\logs", exe_dir);
	CreateDirectoryA(logs_dir, NULL);
	snprintf(log_path, sizeof(log_path), "%s\\odst.log", logs_dir);

	if (!env_get("ODST_PROFILE_NAME", tmp, sizeof(tmp)) && g_st.engine_gamertag[0])
		SetEnvironmentVariableA("ODST_PROFILE_NAME", g_st.engine_gamertag);
	if (!env_get("ODST_GAMERTAG", tmp, sizeof(tmp)) && g_st.engine_gamertag[0])
		SetEnvironmentVariableA("ODST_GAMERTAG", g_st.engine_gamertag);
	SetEnvironmentVariableA("ODST_DISC", g_st.game_data_dir);
	SetEnvironmentVariableA("ODST_DATA", g_st.saves_dir);
	SetEnvironmentVariableA("ODST_CONFIG", config_path);
	SetEnvironmentVariableA("ODST_PROFILES", profiles_dir);
	if (!env_get("ODST_LIVE_ACCOUNT", tmp, sizeof(tmp)))
		SetEnvironmentVariableA("ODST_LIVE_ACCOUNT", live_acct);
	if (!env_get("ODST_VULKAN", tmp, sizeof(tmp)))
		SetEnvironmentVariableA("ODST_VULKAN", "1");
	if (g_st.xbox360_mode)
	{
		if (!env_get("ODST_WINDOW", tmp, sizeof(tmp)))
			SetEnvironmentVariableA("ODST_WINDOW", "1");
		ensure_xenos_shader_pack(exe_dir);
		SetEnvironmentVariableA("ODST_FPS", "30");
		SetEnvironmentVariableA("ODST_INTERPOLATE", "0");
		SetEnvironmentVariableA("ODST_VSYNC", "1");
		SetEnvironmentVariableA("ODST_HD_TEXT", "0");
		SetEnvironmentVariableA("ODST_DRAW_DISTANCE", "1");
		SetEnvironmentVariableA("ODST_ANISOTROPY", "0");
		SetEnvironmentVariableA("ODST_AA", "off");
		SetEnvironmentVariableA("ODST_SHADOW_RES", "512");
		SetEnvironmentVariableA("ODST_SPLITSCREEN_QUALITY", "0");
		SetEnvironmentVariableA("ODST_SPLITSCREEN_SYMMETRIC_HUD", "0");
		SetEnvironmentVariableA("ODST_CONTROLLER_RUMBLE", "1");
		SetEnvironmentVariableA("ODST_LAN", "1");
		SetEnvironmentVariableA("ODST_LIVE_SERVER", "");
		SetEnvironmentVariableA("ODST_XBOX360_PURE", "1");
		if (strcmp(g_st.x360_res, "hd") == 0)
		{
			SetEnvironmentVariableA("ODST_RENDER_WIDTH", NULL);
			SetEnvironmentVariableA("ODST_RENDER_HEIGHT", NULL);
		}
		else
		{
			SetEnvironmentVariableA("ODST_RENDER_WIDTH", "1152");
			SetEnvironmentVariableA("ODST_RENDER_HEIGHT", "640");
		}
		if (g_st.xenos_pack_ready)
			SetEnvironmentVariableA("ODST_SHADER_PACK", g_st.xenos_pack_path);
		else if (g_st.shader_pack_ready)
			SetEnvironmentVariableA("ODST_SHADER_PACK", g_st.shader_pack_path);
	}
	else
	{
		/* PC mode: leave ODST_WINDOW unset so port_config.c reads halo3_odst.ini at native desktop res. */
		ensure_pc_hd_ini_defaults(config_path);
		if (g_st.shader_pack_ready)
			SetEnvironmentVariableA("ODST_SHADER_PACK", g_st.shader_pack_path);
	}
	SetEnvironmentVariableA("HALO_DISABLE_SELF_UPDATE", "1");
	if (!env_get("ODST_LIVE_SERVER", tmp, sizeof(tmp)))
		SetEnvironmentVariableA("ODST_LIVE_SERVER", "");
	if (g_st.relay_addr[0])
		SetEnvironmentVariableA("HALO_FABER_RELAY_ADDR", g_st.relay_addr);
	if (g_st.cosmetics_file[0])
		SetEnvironmentVariableA("HALO_FABER_COSMETICS_FILE", g_st.cosmetics_file);
	if (g_st.hubs_file[0])
		SetEnvironmentVariableA("HALO_FABER_HUBS_FILE", g_st.hubs_file);
	SetEnvironmentVariableA("HALO_FABER_API_URL", g_st.api_url[0] ? g_st.api_url : "https://halostats.cc");
	if (!g_st.xbox360_mode && g_st.blam_live_url[0])
	{
		SetEnvironmentVariableA("HALO_FABER_BLAM_LIVE_URL", g_st.blam_live_url);
		SetEnvironmentVariableA("ODST_BLAM_LIVE_URL", g_st.blam_live_url);
		SetEnvironmentVariableA("HALO_BLAM_TITLE_ID", APP_BLAM_TITLE_ID);
	}

	memset(&sa, 0, sizeof(sa));
	sa.nLength = sizeof(sa);
	sa.bInheritHandle = TRUE;
	hlog = CreateFileA(log_path, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
		&sa, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);

	memset(&si, 0, sizeof(si));
	si.cb = sizeof(si);
	if (hlog != INVALID_HANDLE_VALUE)
	{
		si.dwFlags = STARTF_USESTDHANDLES;
		si.hStdOutput = hlog;
		si.hStdError = hlog;
		si.hStdInput = INVALID_HANDLE_VALUE;
		inherit = TRUE;
		cflags = CREATE_NO_WINDOW;
	}
	memset(&pi, 0, sizeof(pi));
	snprintf(cmdline, sizeof(cmdline), "\"%s\"", g_st.engine_exe_path);
	if (!CreateProcessA(g_st.engine_exe_path, cmdline, NULL, NULL, inherit, cflags, NULL, exe_dir, &si, &pi))
	{
		DWORD err = GetLastError();
		if (hlog != INVALID_HANDLE_VALUE) CloseHandle(hlog);
		return (int)err;
	}
	WaitForSingleObject(pi.hProcess, INFINITE);
	GetExitCodeProcess(pi.hProcess, &exit_code);
	CloseHandle(pi.hThread);
	CloseHandle(pi.hProcess);
	if (hlog != INVALID_HANDLE_VALUE) CloseHandle(hlog);
	return (int)exit_code;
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
	snprintf(line, sizeof(line), "%s   |   v" APP_VERSION "   |   Master game_id=%d", APP_SUBTITLE, APP_GAME_ID);
	TextOutA(hdc, 26, banner_h - 36, line, (int)strlen(line));

	draw_card_box(hdc, 24, banner_h + 20, w - 48, 92, RGB(16, 24, 42), RGB(48, 72, 108));
	SelectObject(hdc, f_sec);
	SetTextColor(hdc, APP_ACCENT);
	TextOutA(hdc, 40, banner_h + 32, "ENGINE, SHADERS & CONTENT STATUS", 32);
	SelectObject(hdc, f_body);
	SetTextColor(hdc, RGB(226, 236, 248));
	snprintf(line, sizeof(line), "Engine: %s   |   Shaders: %s   |   Lite64: %s   |   Xbox 360 Disc: %s (%d .map)",
		g_st.engine_exe_ready ? "READY" : "MISSING",
		g_st.shader_pack_ready ? "READY" : "MISSING",
		g_st.lite64_ready ? "READY" : "MISSING",
		g_st.xbox_xex_ready ? "READY" : "IMPORT NEEDED",
		g_st.xbox_maps);
	TextOutA(hdc, 40, banner_h + 56, line, (int)strlen(line));
	SetTextColor(hdc, RGB(148, 174, 206));
	snprintf(line, sizeof(line), "Identity: %s   |   Data Dir: %s",
		g_st.faber_gamertag[0] ? g_st.faber_gamertag : "Offline",
		g_st.game_data_dir[0] ? g_st.game_data_dir : "(Import Xbox 360 Halo 3: ODST ISO inside FaberOnline)");
	TextOutA(hdc, 40, banner_h + 80, line, (int)strlen(line));

	draw_card_box(hdc, 24, banner_h + 124, w - 48, 106, RGB(16, 24, 42), RGB(48, 72, 108));
	SelectObject(hdc, f_sec);
	SetTextColor(hdc, APP_ACCENT);
	TextOutA(hdc, 40, banner_h + 136, "FABERONLINE BRIDGE & CGNAT RELAY", 32);
	SelectObject(hdc, f_body);
	SetTextColor(hdc, RGB(226, 236, 248));
	snprintf(line, sizeof(line), "NAT / Relay: %s", g_st.cgnat_status);
	TextOutA(hdc, 40, banner_h + 160, line, (int)strlen(line));
	SetTextColor(hdc, RGB(148, 174, 206));
	snprintf(line, sizeof(line), "Upstream: %s", APP_UPSTREAM);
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
			const char *d = g_st.game_data_dir[0] ? g_st.game_data_dir : (g_st.data_dir[0] ? g_st.data_dir : g_st.xbox_dir);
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

static int blam_http_get(const wchar_t *host, INTERNET_PORT port, int use_tls,
	const wchar_t *path, unsigned char *out_buf, DWORD out_cap, DWORD *out_len, DWORD *out_status)
{
	HINTERNET h_sess = NULL, h_conn = NULL, h_req = NULL;
	wchar_t headers[160];
	DWORD flags = use_tls ? WINHTTP_FLAG_SECURE : 0;
	DWORD status = 0, ssz = sizeof(status), total = 0, avail = 0;
	DWORD policy = WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
	int ok = 0;

	if (out_len) *out_len = 0;
	if (out_status) *out_status = 0;
	swprintf(headers, 160, L"X-Blam-Title-Id: %hs\r\nX-Blam-Game-Id: %d\r\n", APP_BLAM_TITLE_ID, APP_GAME_ID);
	h_sess = WinHttpOpen(L"FaberODST/" L"0.10.9", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
		WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
	if (!h_sess) return 0;
	WinHttpSetTimeouts(h_sess, 4000, 4000, 4000, 4000);
	h_conn = WinHttpConnect(h_sess, host, port, 0);
	if (!h_conn) goto done;
	h_req = WinHttpOpenRequest(h_conn, L"GET", path, NULL, WINHTTP_NO_REFERER,
		WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
	if (!h_req) goto done;
	WinHttpSetOption(h_req, WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof(policy));
	if (!WinHttpSendRequest(h_req, headers, (DWORD)-1L, WINHTTP_NO_REQUEST_DATA, 0, 0, 0)) goto done;
	if (!WinHttpReceiveResponse(h_req, NULL)) goto done;
	WinHttpQueryHeaders(h_req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
		WINHTTP_HEADER_NAME_BY_INDEX, &status, &ssz, WINHTTP_NO_HEADER_INDEX);
	if (out_status) *out_status = status;
	while (WinHttpQueryDataAvailable(h_req, &avail) && avail > 0)
	{
		DWORD read = 0;
		DWORD take = avail;
		if (total + take >= out_cap)
		{
			if (total + 1 >= out_cap) break;
			take = out_cap - 1 - total;
		}
		if (!WinHttpReadData(h_req, out_buf + total, take, &read)) break;
		total += read;
		if (read == 0) break;
	}
	if (out_buf && out_cap > 0) out_buf[total] = '\0';
	if (out_len) *out_len = total;
	ok = (status == 200);
done:
	if (h_req) WinHttpCloseHandle(h_req);
	if (h_conn) WinHttpCloseHandle(h_conn);
	if (h_sess) WinHttpCloseHandle(h_sess);
	return ok;
}

static int run_blam_live_probe(const char *raw_url)
{
	char url_copy[256], host_a[128] = "", base_path_a[128] = "";
	const char *p, *slash, *colon;
	int use_tls = 0, is_loop = 0;
	INTERNET_PORT port = 80;
	wchar_t w_host[128], w_health[192], w_ip[192], w_search[256];
	unsigned char buf[32768];
	DWORD len = 0, status = 0;
	char ip_str[64] = "";

	if (!raw_url || !raw_url[0])
	{
		fprintf(stdout, "{\"ok\":false,\"app\":\"%s\",\"error\":\"missing HALO_FABER_BLAM_LIVE_URL\"}\n", APP_DIR_NAME);
		return 1;
	}
	snprintf(url_copy, sizeof(url_copy), "%s", raw_url);
	if (strncmp(url_copy, "https://", 8) == 0) { use_tls = 1; port = 443; p = url_copy + 8; }
	else if (strncmp(url_copy, "http://", 7) == 0) { use_tls = 0; port = 80; p = url_copy + 7; }
	else
	{
		fprintf(stdout, "{\"ok\":false,\"app\":\"%s\",\"error\":\"invalid URL scheme\"}\n", APP_DIR_NAME);
		return 1;
	}
	slash = strchr(p, '/');
	if (slash)
	{
		size_t hlen = (size_t)(slash - p);
		if (hlen >= sizeof(host_a)) hlen = sizeof(host_a) - 1;
		memcpy(host_a, p, hlen); host_a[hlen] = '\0';
		snprintf(base_path_a, sizeof(base_path_a), "%s", slash);
		while (base_path_a[0] && base_path_a[strlen(base_path_a) - 1] == '/')
			base_path_a[strlen(base_path_a) - 1] = '\0';
	}
	else
	{
		snprintf(host_a, sizeof(host_a), "%s", p);
	}
	colon = strrchr(host_a, ':');
	if (colon && strchr(host_a, ']') == NULL)
	{
		port = (INTERNET_PORT)atoi(colon + 1);
		((char *)colon)[0] = '\0';
	}
	is_loop = (strcmp(host_a, "127.0.0.1") == 0 || _stricmp(host_a, "localhost") == 0 || strcmp(host_a, "::1") == 0);
	if (!host_a[0] || port == 0 || (!use_tls && !is_loop))
	{
		fprintf(stdout, "{\"ok\":false,\"app\":\"%s\",\"error\":\"insecure or invalid Blam Live URL\"}\n", APP_DIR_NAME);
		return 1;
	}
	MultiByteToWideChar(CP_UTF8, 0, host_a, -1, w_host, 128);
	swprintf(w_health, 192, L"%hs/health", base_path_a);
	swprintf(w_ip, 192, L"%hs/ip", base_path_a);
	swprintf(w_search, 256, L"%hs/api/session/search?transport=direct", base_path_a);

	if (!blam_http_get(w_host, port, use_tls, w_health, buf, sizeof(buf), &len, &status))
	{
		fprintf(stdout, "{\"ok\":false,\"app\":\"%s\",\"error\":\"/health failed\",\"status\":%lu}\n", APP_DIR_NAME, (unsigned long)status);
		return 1;
	}
	if (!blam_http_get(w_host, port, use_tls, w_ip, buf, sizeof(buf), &len, &status) || len == 0)
	{
		fprintf(stdout, "{\"ok\":false,\"app\":\"%s\",\"error\":\"/ip failed\",\"status\":%lu}\n", APP_DIR_NAME, (unsigned long)status);
		return 1;
	}
	snprintf(ip_str, sizeof(ip_str), "%.*s", (int)(len < 63 ? len : 63), (const char *)buf);
	while (ip_str[0] && (ip_str[strlen(ip_str) - 1] == '\r' || ip_str[strlen(ip_str) - 1] == '\n' || ip_str[strlen(ip_str) - 1] == ' '))
		ip_str[strlen(ip_str) - 1] = '\0';

	if (!blam_http_get(w_host, port, use_tls, w_search, buf, sizeof(buf), &len, &status) ||
		len < 48 + 80 + 12 + 17 ||
		memcmp(buf, "_blf", 4) != 0 ||
		memcmp(buf + 128, "xssr", 4) != 0 ||
		memcmp(buf + len - 17, "_eof", 4) != 0)
	{
		fprintf(stdout, "{\"ok\":false,\"app\":\"%s\",\"error\":\"/api/session/search BLF check failed\",\"status\":%lu,\"bytes\":%lu}\n",
			APP_DIR_NAME, (unsigned long)status, (unsigned long)len);
		return 1;
	}
	fprintf(stdout, "{\"ok\":true,\"app\":\"%s\",\"title_id\":\"%s\",\"ip\":\"%s\",\"search_blf_bytes\":%lu}\n",
		APP_DIR_NAME, APP_BLAM_TITLE_ID, ip_str, (unsigned long)len);
	return 0;
}

int main(int argc, char **argv)
{
	DWORD parent_pid = 0;
	int check_gate = 0, smoke_test = 0, no_exec = 0, i;
	int cli_xbox360 = 0, blam_probe = 0;
	char cli_x360_res[16] = "";
	int gate_ok;
	char exe_dir[640], xbox_maps_dir[700];
	WNDCLASSA wc;
	MSG msg;

	{
		HMODULE u32 = LoadLibraryA("user32.dll");
		if (u32)
		{
			BOOL (WINAPI *dpi_fn)(void) = (BOOL (WINAPI *)(void))GetProcAddress(u32, "SetProcessDPIAware");
			if (dpi_fn) dpi_fn();
		}
	}

	for (i = 1; i < argc; i++)
	{
		if (strcmp(argv[i], "--check-gate") == 0) check_gate = 1;
		else if (strcmp(argv[i], "--smoke-test") == 0) smoke_test = 1;
		else if (strcmp(argv[i], "--blam-live-probe") == 0) blam_probe = 1;
		else if (strcmp(argv[i], "--no-exec") == 0) no_exec = 1;
		else if (strcmp(argv[i], "--xbox360") == 0) cli_xbox360 = 1;
		else if (strncmp(argv[i], "--x360-res=", 11) == 0)
		{
			if (_stricmp(argv[i] + 11, "hd") == 0) snprintf(cli_x360_res, sizeof(cli_x360_res), "hd");
			else snprintf(cli_x360_res, sizeof(cli_x360_res), "640p");
		}
	}

	gate_ok = check_suite_launch_gate(&parent_pid);
	if (!gate_ok)
	{
		if (check_gate || smoke_test || blam_probe)
		{
			fprintf(stderr, "GATE_BLOCKED: %s must be launched via FaberOnline.exe\n", APP_DIR_NAME);
			return 78;
		}
		launch_parent_faberonline();
		return 78;
	}
	if (check_gate)
	{
		printf("GATE_OK app=%s parent_pid=%lu game_id=%d version=%s\n", APP_DIR_NAME, (unsigned long)parent_pid, APP_GAME_ID, APP_VERSION);
		return 0;
	}
	if (blam_probe)
	{
		char url_env[256];
		env_get("HALO_FABER_BLAM_LIVE_URL", url_env, sizeof(url_env));
		return run_blam_live_probe(url_env);
	}

	memset(&g_st, 0, sizeof(g_st));
	snprintf(g_st.x360_res, sizeof(g_st.x360_res), "640p");
	{
		char xm[16], xr[16];
		if (env_get("HALO_XBOX360_MODE", xm, sizeof(xm)) && (strcmp(xm, "1") == 0 || _stricmp(xm, "true") == 0))
			g_st.xbox360_mode = 1;
		if (env_get("HALO_XBOX360_RES", xr, sizeof(xr)) && _stricmp(xr, "hd") == 0)
			snprintf(g_st.x360_res, sizeof(g_st.x360_res), "hd");
	}
	if (cli_xbox360) g_st.xbox360_mode = 1;
	if (cli_x360_res[0]) snprintf(g_st.x360_res, sizeof(g_st.x360_res), "%s", cli_x360_res);
	env_get("HALO_FABER_CONTENT_SOURCE", g_st.content_source, sizeof(g_st.content_source));
	env_get("HALO_FABER_DATA_DIR", g_st.data_dir, sizeof(g_st.data_dir));
	env_get("HALO_FABER_XBOX_DIR", g_st.xbox_dir, sizeof(g_st.xbox_dir));
	env_get("HALO_FABER_MCC_DIR", g_st.mcc_dir, sizeof(g_st.mcc_dir));
	env_get("HALO_FABER_RELAY_ADDR", g_st.relay_addr, sizeof(g_st.relay_addr));
	env_get("HALO_FABER_API_URL", g_st.api_url, sizeof(g_st.api_url));
	env_get("HALO_FABER_BLAM_LIVE_URL", g_st.blam_live_url, sizeof(g_st.blam_live_url));
	load_faber_bridge_env();
	snprintf(g_st.cgnat_status, sizeof(g_st.cgnat_status),
		"Ready (relay=%s). Click TEST CGNAT / RELAY to probe.", g_st.relay_addr[0] ? g_st.relay_addr : "127.0.0.1:47800");

	get_exe_dir(exe_dir, sizeof(exe_dir));
	resolve_engine_paths(exe_dir);
	snprintf(xbox_maps_dir, sizeof(xbox_maps_dir), "%s\\maps", g_st.game_data_dir[0] ? g_st.game_data_dir : g_st.xbox_dir);
	g_st.xbox_maps = count_maps_in(xbox_maps_dir);
	g_st.mcc_maps = count_maps_in(g_st.mcc_dir);
	load_banner_wic();

	if (smoke_test)
	{
		printf("{\"ok\":true,\"app\":\"%s\",\"slug\":\"%s\",\"version\":\"%s\",\"engine\":\"%s\",\"game_id\":%d,\"parent_pid\":%lu,\"banner_loaded\":%s,\"banner_w\":%d,\"banner_h\":%d,\"source\":\"%s\",\"engine_exe_ready\":%s,\"shader_pack_ready\":%s,\"xenos_pack_ready\":%s,\"xbox360_mode\":%s,\"x360_res\":\"%s\",\"lite64_ready\":%s,\"xbox_xex_ready\":%s,\"xbox_maps\":%d,\"mcc_maps\":%d,\"gamertag\":\"%s\",\"identity_linked\":%s,\"blam_live_configured\":%s}\n",
			APP_DIR_NAME, APP_SLUG, APP_VERSION, APP_ENGINE_NAME, APP_GAME_ID, (unsigned long)parent_pid,
			g_st.banner_bmp ? "true" : "false", g_st.banner_w, g_st.banner_h,
			g_st.content_source[0] ? g_st.content_source : "none",
			g_st.engine_exe_ready ? "true" : "false",
			g_st.shader_pack_ready ? "true" : "false",
			g_st.xenos_pack_ready ? "true" : "false",
			g_st.xbox360_mode ? "true" : "false",
			g_st.x360_res,
			g_st.lite64_ready ? "true" : "false",
			g_st.xbox_xex_ready ? "true" : "false",
			g_st.xbox_maps, g_st.mcc_maps,
			g_st.faber_gamertag,
			(g_st.player_id[0] && g_st.xuid_hex[0]) ? "true" : "false",
			g_st.blam_live_url[0] ? "true" : "false");
		if (g_st.banner_bmp) DeleteObject(g_st.banner_bmp);
		if (g_st.com_ok) CoUninitialize();
		return 0;
	}

	if (!no_exec && g_st.engine_exe_ready && g_st.xbox_xex_ready)
	{
		int rc = launch_real_engine(exe_dir);
		if (g_st.banner_bmp) DeleteObject(g_st.banner_bmp);
		if (g_st.com_ok) CoUninitialize();
		return rc;
	}

	memset(&wc, 0, sizeof(wc));
	wc.lpfnWndProc = wnd_proc;
	wc.hInstance = GetModuleHandleA(NULL);
	wc.lpszClassName = "FaberLauncherWnd_" APP_SLUG;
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
