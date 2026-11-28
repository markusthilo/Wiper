/* wiper.c — Windows GUI for Wiper (MinGW-w64)
 * Author: Markus Thilo <markus.thilo@gmail.com>
 * License: GPL-3
 *
 * GUI layout/look formerly in gui.json is hardcoded below.
 * Runtime config: config.toml ; labels: labels_*.toml
 */

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0601

#include <windows.h>
#include <windowsx.h>
#include <winioctl.h>
#include <commctrl.h>
#include <shellapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <time.h>
#include "toml.h"

#ifndef _strdup
#define _strdup strdup
#endif

const char *VERSION = "0.4.0_2026-11-28";

/* ---- Hardcoded GUI defs (formerly gui.json) ---- */
typedef struct GuiDefs {
	const char *appicon;
	int pad_factor;
	int row_weights[10];
	int row_min_heights[10];
	int column_weights[3];
	int column_min_widths[3];
	double min_height_factor;
	double min_width_factor;
	int tree_id;
	int tree_info;
	int tree_size;
	int box_width;
	int start_button_width;
	COLORREF green_fg, green_bg;
	COLORREF red_fg, red_bg;
	int symbol_factor;
	COLORREF symbol_fg, symbol_bg;
} GuiDefs;

static const GuiDefs GUI = {
	.appicon = "appicon.png",
	.pad_factor = 1,
	.row_weights = {1, 0, 0, 0, 0, 0, 0, 0, 1, 0},
	.row_min_heights = {10, 0, 0, 0, 0, 0, 0, 0, 0, 0},
	.column_weights = {1, 1, 1},
	.column_min_widths = {20, 20, 20},
	.min_height_factor = 0.5,
	.min_width_factor = 1.0,
	.tree_id = 16,
	.tree_info = 20,
	.tree_size = 12,
	.box_width = 10,
	.start_button_width = 28,
	.green_fg = RGB(0, 0, 0),
	.green_bg = RGB(152, 251, 152),	/* pale green */
	.red_fg = RGB(0, 0, 0),
	.red_bg = RGB(255, 127, 80),	/* coral */
	.symbol_factor = 4,
	.symbol_fg = RGB(255, 0, 0),
	.symbol_bg = RGB(255, 255, 255),
};

/* Control IDs */
enum {
	IDC_DRIVE_LIST = 1001,
	IDC_TASK, IDC_WIPE_BS, IDC_VERIFY_BS, IDC_VALUE,
	IDC_OFFSET, IDC_OMIT, IDC_G_BLOCKS, IDC_MAX_ERRORS, IDC_MAX_RETRIES,
	IDC_CREATE, IDC_FS, IDC_LABEL, IDC_HEADLINE,
	IDC_START, IDC_LANG, IDC_SHUTDOWN, IDC_QUIT,
	IDC_INFO, IDC_TIMER_REFRESH = 2001
};

#define MAX_DRIVES 64
#define MAX_PATH_U 512
#define MAX_LABEL_LANG 16
#define MAX_TASK 16

typedef struct AppConfig {
	wchar_t app_dir[MAX_PATH_U];
	wchar_t local_path[MAX_PATH_U];
	wchar_t zd_path[MAX_PATH_U];
	wchar_t labels_dir[MAX_PATH_U];
	char settings_name[64];
	char log_name[128];
	char log_level[32];
	int keep_log;
	int refresh_ms;
	char default_lang[64];
	char default_task[8];
	int default_wipe_ssd_bs;
	int default_wipe_hdd_bs;
	int default_verify_bs;
	int default_value;
	long long default_w_offset, default_w_omit;
	long long default_vg_offset, default_vg_omit;
	int default_g_blocks;
	int default_max_errors, default_max_retries;
	char default_create[16];
	char default_fs[16];
	char default_label[64];
	char default_head_line[256];
	int assign_attempts;
	int shutdown_delay;
	char lang_names[MAX_LABEL_LANG][64];
	char lang_files[MAX_LABEL_LANG][128];
	int nlang;
} AppConfig;

typedef struct Labels {
	char select_target[128];
	char wipe[64];
	char verify[64];
	char quit[64];
	char abort[64];
	char error[64];
	char warning[64];
	char info[64];
	char shutdown[64];
	char language[64];
	char wipe_blocksize[64];
	char verify_blocksize[64];
	char value[64];
	char offset[64];
	char omit[64];
	char g_blocks[64];
	char max_errors[64];
	char max_retries[64];
	char label[64];
	char head_line[64];
	char default_head_line[128];
	char zd_not_found[128];
	char admin_required[128];
	char wipe_warning[256];
	char abort_warning[256];
	char finished[64];
	char aborted_by_user[64];
	char task_keys[MAX_TASK][16];
	char task_vals[MAX_TASK][256];
	int ntask;
	char create_keys[8][16];
	char create_vals[8][256];
	int ncreate;
	char fs_keys[8][16];
	char fs_vals[8][256];
	int nfs;
} Labels;

typedef struct Settings {
	char lang[64];
	char task[8];
	int wipe_ssd_bs, wipe_hdd_bs, verify_bs, value;
	long long w_offset, w_omit, vg_offset, vg_omit;
	int g_blocks, max_errors, max_retries;
	char create[16], fs[16], label[64], head_line[256];
	wchar_t target_id[64];
	int wipe_bs;
	long long offset, omit;
} Settings;

typedef struct DriveInfo {
	wchar_t id[64];
	wchar_t info[256];
	wchar_t size[64];
	int forbidden;
	int number;
} DriveInfo;

static HINSTANCE g_inst;
static HWND g_hwnd;
static AppConfig g_cfg;
static Labels g_lab;
static Settings g_set;
static DriveInfo g_drives[MAX_DRIVES];
static int g_ndrives;
static HANDLE g_worker;
static volatile LONG g_abort;
static int g_busy;
static int g_pad = 8;
static HWND g_lbl[16];
enum {
	LBL_WIPE_BS = 0, LBL_VERIFY_BS, LBL_VALUE, LBL_OFFSET, LBL_OMIT, LBL_G_BLOCKS,
	LBL_MAX_ERR, LBL_MAX_RET, LBL_LABEL, LBL_HEAD, LBL_LANG, LBL_COUNT
};

/* UTF-8 helpers */
static void u8_to_wide(const char *s, wchar_t *out, int n) {
	if (!s) { out[0] = 0; return; }
	MultiByteToWideChar(CP_UTF8, 0, s, -1, out, n);
}
static void wide_to_u8(const wchar_t *s, char *out, int n) {
	if (!s) { out[0] = 0; return; }
	WideCharToMultiByte(CP_UTF8, 0, s, -1, out, n, NULL, NULL);
}

static void path_join(wchar_t *dst, int n, const wchar_t *a, const wchar_t *b) {
	_snwprintf(dst, n, L"%s\\%s", a, b);
	dst[n - 1] = 0;
}

static void resolve_path_u8(const char *value, const wchar_t *app_dir, wchar_t *out, int n) {
	wchar_t wval[MAX_PATH_U];
	u8_to_wide(value, wval, MAX_PATH_U);
	if (wcsncmp(wval, L"$HOME/", 6) == 0 || wcsncmp(wval, L"$HOME\\", 6) == 0) {
		wchar_t home[MAX_PATH_U];
		GetEnvironmentVariableW(L"USERPROFILE", home, MAX_PATH_U);
		path_join(out, n, home, wval + 6);
	} else if (wcsncmp(wval, L"$APP/", 5) == 0 || wcsncmp(wval, L"$APP\\", 5) == 0) {
		path_join(out, n, app_dir, wval + 5);
	} else {
		wcsncpy(out, wval, n);
		out[n - 1] = 0;
	}
}

static char *toml_str_dup(toml_table_t *tab, const char *key, const char *def) {
	toml_datum_t d = toml_string_in(tab, key);
	if (!d.ok) {
		char *s = _strdup(def ? def : "");
		return s;
	}
	return d.u.s;	/* already malloc'd by tomlc99 */
}

static int64_t toml_int_def(toml_table_t *tab, const char *key, int64_t def) {
	toml_datum_t d = toml_int_in(tab, key);
	return d.ok ? d.u.i : def;
}

static void copy_str(char *dst, int n, const char *src) {
	size_t len;
	if (n <= 0) return;
	if (!src) src = "";
	len = strlen(src);
	if (len >= (size_t)n) len = (size_t)n - 1;
	memcpy(dst, src, len);
	dst[len] = '\0';
}

static int load_config(void) {
	wchar_t path[MAX_PATH_U];
	char err[256];
	FILE *fp;
	toml_table_t *tab, *labs;
	int i;

	GetModuleFileNameW(NULL, g_cfg.app_dir, MAX_PATH_U);
	{ wchar_t *slash = wcsrchr(g_cfg.app_dir, L'\\'); if (slash) *slash = 0; }

	path_join(path, MAX_PATH_U, g_cfg.app_dir, L"config.toml");
	fp = _wfopen(path, L"r");
	if (!fp) {
		MessageBoxW(NULL, L"Could not open config.toml", L"Wiper", MB_ICONERROR);
		return -1;
	}
	tab = toml_parse_file(fp, err, sizeof(err));
	fclose(fp);
	if (!tab) {
		wchar_t msg[512];
		u8_to_wide(err, msg, 512);
		MessageBoxW(NULL, msg, L"Wiper config.toml", MB_ICONERROR);
		return -1;
	}

	{
		toml_datum_t d;
		d = toml_string_in(tab, "local_path");
		if (d.ok) { resolve_path_u8(d.u.s, g_cfg.app_dir, g_cfg.local_path, MAX_PATH_U); free(d.u.s); }
		d = toml_string_in(tab, "zd_path");
		if (d.ok) { resolve_path_u8(d.u.s, g_cfg.app_dir, g_cfg.zd_path, MAX_PATH_U); free(d.u.s); }
		d = toml_string_in(tab, "labels_dir_path");
		if (d.ok) { resolve_path_u8(d.u.s, g_cfg.app_dir, g_cfg.labels_dir, MAX_PATH_U); free(d.u.s); }
		d = toml_string_in(tab, "settings_name");
		if (d.ok) { copy_str(g_cfg.settings_name, sizeof(g_cfg.settings_name), d.u.s); free(d.u.s); }
		else copy_str(g_cfg.settings_name, sizeof(g_cfg.settings_name), "settings.json");
		d = toml_string_in(tab, "log_name");
		if (d.ok) { copy_str(g_cfg.log_name, sizeof(g_cfg.log_name), d.u.s); free(d.u.s); }
		d = toml_string_in(tab, "log_level");
		if (d.ok) { copy_str(g_cfg.log_level, sizeof(g_cfg.log_level), d.u.s); free(d.u.s); }
		d = toml_string_in(tab, "default_lang");
		if (d.ok) { copy_str(g_cfg.default_lang, sizeof(g_cfg.default_lang), d.u.s); free(d.u.s); }
		d = toml_string_in(tab, "default_task");
		if (d.ok) { copy_str(g_cfg.default_task, sizeof(g_cfg.default_task), d.u.s); free(d.u.s); }
		d = toml_string_in(tab, "default_create");
		if (d.ok) { copy_str(g_cfg.default_create, sizeof(g_cfg.default_create), d.u.s); free(d.u.s); }
		d = toml_string_in(tab, "default_fs");
		if (d.ok) { copy_str(g_cfg.default_fs, sizeof(g_cfg.default_fs), d.u.s); free(d.u.s); }
		d = toml_string_in(tab, "default_label");
		if (d.ok) { copy_str(g_cfg.default_label, sizeof(g_cfg.default_label), d.u.s); free(d.u.s); }
		d = toml_string_in(tab, "default_head_line");
		if (d.ok) { copy_str(g_cfg.default_head_line, sizeof(g_cfg.default_head_line), d.u.s); free(d.u.s); }
	}
	g_cfg.keep_log = (int)toml_int_def(tab, "keep_log", 30);
	g_cfg.refresh_ms = (int)toml_int_def(tab, "refresh_ms", 2000);
	g_cfg.default_wipe_ssd_bs = (int)toml_int_def(tab, "default_wipe_ssd_bs", 4096);
	g_cfg.default_wipe_hdd_bs = (int)toml_int_def(tab, "default_wipe_hdd_bs", 65536);
	g_cfg.default_verify_bs = (int)toml_int_def(tab, "default_verify_bs", 65536);
	g_cfg.default_value = (int)toml_int_def(tab, "default_value", 0);
	g_cfg.default_w_offset = toml_int_def(tab, "default_w_offset", 0);
	g_cfg.default_w_omit = toml_int_def(tab, "default_w_omit", 0);
	g_cfg.default_vg_offset = toml_int_def(tab, "default_vg_offset", 13639680);
	g_cfg.default_vg_omit = toml_int_def(tab, "default_vg_omit", 2023424);
	g_cfg.default_g_blocks = (int)toml_int_def(tab, "default_g_blocks", 10000);
	g_cfg.default_max_errors = (int)toml_int_def(tab, "default_max_errors", 200);
	g_cfg.default_max_retries = (int)toml_int_def(tab, "default_max_retries", 200);
	g_cfg.assign_attempts = (int)toml_int_def(tab, "assign_attempts", 10);
	g_cfg.shutdown_delay = (int)toml_int_def(tab, "shutdown_delay", 60);

	g_cfg.nlang = 0;
	labs = toml_table_in(tab, "labels");
	if (labs) {
		for (i = 0; ; i++) {
			const char *k = toml_key_in(labs, i);
			toml_datum_t d;
			if (!k) break;
			if (g_cfg.nlang >= MAX_LABEL_LANG) break;
			d = toml_string_in(labs, k);
			if (!d.ok) continue;
			copy_str(g_cfg.lang_names[g_cfg.nlang], sizeof(g_cfg.lang_names[0]), k);
			copy_str(g_cfg.lang_files[g_cfg.nlang], sizeof(g_cfg.lang_files[0]), d.u.s);
			free(d.u.s);
			g_cfg.nlang++;
		}
	}
	toml_free(tab);
	CreateDirectoryW(g_cfg.local_path, NULL);
	return 0;
}

static void load_table_map(toml_table_t *tab, char keys[][16], char vals[][256], int *n, int maxn, int keylen) {
	int i;
	*n = 0;
	if (!tab) return;
	for (i = 0; ; i++) {
		const char *k = toml_key_in(tab, i);
		toml_datum_t d;
		if (!k) break;
		if (*n >= maxn) break;
		d = toml_string_in(tab, k);
		if (!d.ok) continue;
		strncpy(keys[*n], k, keylen - 1);
		keys[*n][keylen - 1] = 0;
		copy_str(vals[*n], 256, d.u.s);
		free(d.u.s);
		(*n)++;
	}
}

static int load_labels(const char *lang) {
	wchar_t path[MAX_PATH_U], wfile[128];
	char err[256], *s;
	FILE *fp;
	toml_table_t *tab;
	int i;
	const char *file = NULL;

	for (i = 0; i < g_cfg.nlang; i++)
		if (strcmp(g_cfg.lang_names[i], lang) == 0) { file = g_cfg.lang_files[i]; break; }
	if (!file && g_cfg.nlang > 0) file = g_cfg.lang_files[0];
	if (!file) return -1;

	u8_to_wide(file, wfile, 128);
	path_join(path, MAX_PATH_U, g_cfg.labels_dir, wfile);
	fp = _wfopen(path, L"r");
	if (!fp) return -1;
	tab = toml_parse_file(fp, err, sizeof(err));
	fclose(fp);
	if (!tab) return -1;

#define LGET(field, def) do { s = toml_str_dup(tab, #field, def); copy_str(g_lab.field, sizeof(g_lab.field), s); free(s); } while (0)
	LGET(select_target, "Choose target drive");
	LGET(wipe, "Wipe %");
	LGET(verify, "Verify %");
	LGET(quit, "Quit");
	LGET(abort, "Abort wiping");
	LGET(error, "Error");
	LGET(warning, "Warning");
	LGET(info, "Info");
	LGET(shutdown, "Shutdown when done");
	LGET(language, "Language");
	LGET(wipe_blocksize, "Block size to wipe");
	LGET(verify_blocksize, "Block size to verify");
	LGET(value, "Byte value");
	LGET(offset, "Byte offset");
	LGET(omit, "Omit bytes");
	LGET(g_blocks, "Blocks to check");
	LGET(max_errors, "Max. errors");
	LGET(max_retries, "Max. retries");
	LGET(label, "Volume label");
	LGET(head_line, "Head of log");
	LGET(default_head_line, "This is the log of the wipe process");
	LGET(zd_not_found, "zd-win.exe not found at %");
	LGET(admin_required, "Administrator privileges are required to run %");
	LGET(wipe_warning, "If you continue, data on % will be erased. Continue?");
	LGET(abort_warning, "Process is running! Abort and exit?");
	LGET(finished, "Process has finished");
	LGET(aborted_by_user, "Process was aborted by user");
#undef LGET

	load_table_map(toml_table_in(tab, "tasks"), g_lab.task_keys, g_lab.task_vals, &g_lab.ntask, MAX_TASK, 16);
	load_table_map(toml_table_in(tab, "create"), g_lab.create_keys, g_lab.create_vals, &g_lab.ncreate, 8, 16);
	load_table_map(toml_table_in(tab, "fs"), g_lab.fs_keys, g_lab.fs_vals, &g_lab.nfs, 8, 16);
	toml_free(tab);
	copy_str(g_set.lang, sizeof(g_set.lang), lang);
	return 0;
}

static void defaults_settings(void) {
	copy_str(g_set.lang, sizeof(g_set.lang), g_cfg.default_lang);
	copy_str(g_set.task, sizeof(g_set.task), g_cfg.default_task);
	g_set.wipe_ssd_bs = g_cfg.default_wipe_ssd_bs;
	g_set.wipe_hdd_bs = g_cfg.default_wipe_hdd_bs;
	g_set.verify_bs = g_cfg.default_verify_bs;
	g_set.value = g_cfg.default_value;
	g_set.w_offset = g_cfg.default_w_offset;
	g_set.w_omit = g_cfg.default_w_omit;
	g_set.vg_offset = g_cfg.default_vg_offset;
	g_set.vg_omit = g_cfg.default_vg_omit;
	g_set.g_blocks = g_cfg.default_g_blocks;
	g_set.max_errors = g_cfg.default_max_errors;
	g_set.max_retries = g_cfg.default_max_retries;
	copy_str(g_set.create, sizeof(g_set.create), g_cfg.default_create);
	copy_str(g_set.fs, sizeof(g_set.fs), g_cfg.default_fs);
	copy_str(g_set.label, sizeof(g_set.label), g_cfg.default_label);
	copy_str(g_set.head_line, sizeof(g_set.head_line), g_cfg.default_head_line);
	g_set.target_id[0] = 0;
}

static void format_size(ULONGLONG bytes, wchar_t *out, int n) {
	if (bytes >= (1ULL << 40))
		_snwprintf(out, n, L"%.2f TiB", bytes / (double)(1ULL << 40));
	else if (bytes >= (1ULL << 30))
		_snwprintf(out, n, L"%.2f GiB", bytes / (double)(1ULL << 30));
	else if (bytes >= (1ULL << 20))
		_snwprintf(out, n, L"%.2f MiB", bytes / (double)(1ULL << 20));
	else
		_snwprintf(out, n, L"%llu B", (unsigned long long)bytes);
	out[n - 1] = 0;
}

static int is_system_physical(int num) {
	wchar_t sysdir[MAX_PATH_U], vol[] = L"C:\\";
	DWORD serial, maxc, flags;
	wchar_t fsname[64];
	HANDLE h;
	VOLUME_DISK_EXTENTS *ext;
	BYTE buf[256];
	DWORD ret;
	GetSystemDirectoryW(sysdir, MAX_PATH_U);
	vol[0] = sysdir[0];
	if (!GetVolumeInformationW(vol, NULL, 0, &serial, &maxc, &flags, fsname, 64))
		return 0;
	{ wchar_t path[64]; _snwprintf(path, 64, L"\\\\.\\%c:", vol[0]);
	  h = CreateFileW(path, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL); }
	if (h == INVALID_HANDLE_VALUE) return 0;
	ext = (VOLUME_DISK_EXTENTS *)buf;
	if (!DeviceIoControl(h, IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS, NULL, 0, buf, sizeof(buf), &ret, NULL)) {
		CloseHandle(h);
		return 0;
	}
	CloseHandle(h);
	return (int)ext->Extents[0].DiskNumber == num;
}

static void refresh_drives(HWND hwnd) {
	HWND lv = GetDlgItem(hwnd, IDC_DRIVE_LIST);
	int i;
	ListView_DeleteAllItems(lv);
	g_ndrives = 0;
	for (i = 0; i < MAX_DRIVES; i++) {
		wchar_t path[64];
		HANDLE h;
		DISK_GEOMETRY_EX dge;
		DWORD ret;
		LVITEMW item;
		_snwprintf(path, 64, L"\\\\.\\PHYSICALDRIVE%d", i);
		h = CreateFileW(path, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
		if (h == INVALID_HANDLE_VALUE) {
			if (i > 8) break;
			continue;
		}
		memset(&dge, 0, sizeof(dge));
		if (!DeviceIoControl(h, IOCTL_DISK_GET_DRIVE_GEOMETRY_EX, NULL, 0, &dge, sizeof(dge), &ret, NULL)) {
			CloseHandle(h);
			continue;
		}
		CloseHandle(h);
		wcsncpy(g_drives[g_ndrives].id, path, 63);
		g_drives[g_ndrives].number = i;
		g_drives[g_ndrives].forbidden = is_system_physical(i);
		_snwprintf(g_drives[g_ndrives].info, 256, L"Physical drive %d", i);
		format_size((ULONGLONG)dge.DiskSize.QuadPart, g_drives[g_ndrives].size, 64);

		memset(&item, 0, sizeof(item));
		item.mask = LVIF_TEXT | LVIF_PARAM;
		item.iItem = g_ndrives;
		item.pszText = g_drives[g_ndrives].id;
		item.lParam = g_ndrives;
		ListView_InsertItem(lv, &item);
		ListView_SetItemText(lv, g_ndrives, 1, g_drives[g_ndrives].info);
		ListView_SetItemText(lv, g_ndrives, 2, g_drives[g_ndrives].size);
		g_ndrives++;
	}
}

static void append_info(HWND hwnd, const wchar_t *line, int replace_last) {
	HWND ed = GetDlgItem(hwnd, IDC_INFO);
	int len = GetWindowTextLengthW(ed);
	if (replace_last && len > 0) {
		/* delete last line roughly */
		wchar_t *buf = (wchar_t *)malloc((len + 1) * sizeof(wchar_t));
		int i;
		GetWindowTextW(ed, buf, len + 1);
		for (i = len - 1; i >= 0; i--)
			if (buf[i] == L'\n') { buf[i + 1] = 0; break; }
		if (i < 0) buf[0] = 0;
		SetWindowTextW(ed, buf);
		free(buf);
		len = GetWindowTextLengthW(ed);
	}
	SendMessageW(ed, EM_SETSEL, len, len);
	SendMessageW(ed, EM_REPLACESEL, FALSE, (LPARAM)line);
	SendMessageW(ed, EM_REPLACESEL, FALSE, (LPARAM)L"\r\n");
	SendMessageW(ed, EM_SCROLLCARET, 0, 0);
}

static void fill_combos(HWND hwnd) {
	HWND cb;
	int i;
	wchar_t w[512];
	cb = GetDlgItem(hwnd, IDC_TASK);
	SendMessageW(cb, CB_RESETCONTENT, 0, 0);
	for (i = 0; i < g_lab.ntask; i++) {
		u8_to_wide(g_lab.task_vals[i], w, 512);
		SendMessageW(cb, CB_ADDSTRING, 0, (LPARAM)w);
	}
	for (i = 0; i < g_lab.ntask; i++)
		if (strcmp(g_lab.task_keys[i], g_set.task) == 0) {
			SendMessageW(cb, CB_SETCURSEL, i, 0);
			break;
		}
	cb = GetDlgItem(hwnd, IDC_CREATE);
	SendMessageW(cb, CB_RESETCONTENT, 0, 0);
	for (i = 0; i < g_lab.ncreate; i++) {
		u8_to_wide(g_lab.create_vals[i], w, 512);
		SendMessageW(cb, CB_ADDSTRING, 0, (LPARAM)w);
	}
	for (i = 0; i < g_lab.ncreate; i++)
		if (strcmp(g_lab.create_keys[i], g_set.create) == 0) {
			SendMessageW(cb, CB_SETCURSEL, i, 0);
			break;
		}
	cb = GetDlgItem(hwnd, IDC_FS);
	SendMessageW(cb, CB_RESETCONTENT, 0, 0);
	for (i = 0; i < g_lab.nfs; i++) {
		u8_to_wide(g_lab.fs_vals[i], w, 512);
		SendMessageW(cb, CB_ADDSTRING, 0, (LPARAM)w);
	}
	for (i = 0; i < g_lab.nfs; i++)
		if (strcmp(g_lab.fs_keys[i], g_set.fs) == 0) {
			SendMessageW(cb, CB_SETCURSEL, i, 0);
			break;
		}
	cb = GetDlgItem(hwnd, IDC_LANG);
	SendMessageW(cb, CB_RESETCONTENT, 0, 0);
	for (i = 0; i < g_cfg.nlang; i++) {
		u8_to_wide(g_cfg.lang_names[i], w, 512);
		SendMessageW(cb, CB_ADDSTRING, 0, (LPARAM)w);
	}
	for (i = 0; i < g_cfg.nlang; i++)
		if (strcmp(g_cfg.lang_names[i], g_set.lang) == 0) {
			SendMessageW(cb, CB_SETCURSEL, i, 0);
			break;
		}
}

static void set_edit_int(HWND hwnd, int id, long long v) {
	wchar_t buf[64];
	_snwprintf(buf, 64, L"%lld", v);
	SetDlgItemTextW(hwnd, id, buf);
}

static void sync_fields(HWND hwnd) {
	int wipe_bs = (g_set.task[0] == 's') ? g_set.wipe_ssd_bs : g_set.wipe_hdd_bs;
	wchar_t val[8];
	set_edit_int(hwnd, IDC_WIPE_BS, wipe_bs);
	set_edit_int(hwnd, IDC_VERIFY_BS, g_set.verify_bs);
	_snwprintf(val, 8, L"%02x", g_set.value & 0xff);
	SetDlgItemTextW(hwnd, IDC_VALUE, val);
	if (strcmp(g_set.task, "v") == 0 || strcmp(g_set.task, "g") == 0) {
		set_edit_int(hwnd, IDC_OFFSET, g_set.vg_offset);
		set_edit_int(hwnd, IDC_OMIT, g_set.vg_omit);
	} else {
		set_edit_int(hwnd, IDC_OFFSET, g_set.w_offset);
		set_edit_int(hwnd, IDC_OMIT, g_set.w_omit);
	}
	set_edit_int(hwnd, IDC_G_BLOCKS, g_set.g_blocks);
	set_edit_int(hwnd, IDC_MAX_ERRORS, g_set.max_errors);
	set_edit_int(hwnd, IDC_MAX_RETRIES, g_set.max_retries);
	{ wchar_t w[128]; u8_to_wide(g_set.label, w, 128); SetDlgItemTextW(hwnd, IDC_LABEL, w); }
	{ wchar_t w[256]; u8_to_wide(g_set.head_line[0] ? g_set.head_line : g_lab.default_head_line, w, 256);
	  SetDlgItemTextW(hwnd, IDC_HEADLINE, w); }
}

static long long get_edit_ll(HWND hwnd, int id) {
	wchar_t buf[64];
	GetDlgItemTextW(hwnd, id, buf, 64);
	return _wtoi64(buf);
}

static void read_fields(HWND hwnd) {
	int i = (int)SendDlgItemMessageW(hwnd, IDC_TASK, CB_GETCURSEL, 0, 0);
	if (i >= 0 && i < g_lab.ntask) copy_str(g_set.task, sizeof(g_set.task), g_lab.task_keys[i]);
	i = (int)SendDlgItemMessageW(hwnd, IDC_CREATE, CB_GETCURSEL, 0, 0);
	if (i >= 0 && i < g_lab.ncreate) copy_str(g_set.create, sizeof(g_set.create), g_lab.create_keys[i]);
	i = (int)SendDlgItemMessageW(hwnd, IDC_FS, CB_GETCURSEL, 0, 0);
	if (i >= 0 && i < g_lab.nfs) copy_str(g_set.fs, sizeof(g_set.fs), g_lab.fs_keys[i]);
	{
		int bs = (int)get_edit_ll(hwnd, IDC_WIPE_BS);
		if (bs < 4096) bs = 4096;
		if (bs > 1048576) bs = 1048576;
		bs = (bs / 4096) * 4096;
		if (g_set.task[0] == 's') g_set.wipe_ssd_bs = bs; else g_set.wipe_hdd_bs = bs;
		g_set.wipe_bs = bs;
	}
	g_set.verify_bs = (int)get_edit_ll(hwnd, IDC_VERIFY_BS);
	{
		wchar_t buf[16];
		GetDlgItemTextW(hwnd, IDC_VALUE, buf, 16);
		g_set.value = (int)wcstol(buf, NULL, 16) & 0xff;
	}
	g_set.offset = get_edit_ll(hwnd, IDC_OFFSET);
	g_set.omit = get_edit_ll(hwnd, IDC_OMIT);
	if (strcmp(g_set.task, "v") == 0 || strcmp(g_set.task, "g") == 0) {
		g_set.vg_offset = g_set.offset;
		g_set.vg_omit = g_set.omit;
	} else {
		g_set.w_offset = g_set.offset;
		g_set.w_omit = g_set.omit;
	}
	g_set.g_blocks = (int)get_edit_ll(hwnd, IDC_G_BLOCKS);
	g_set.max_errors = (int)get_edit_ll(hwnd, IDC_MAX_ERRORS);
	g_set.max_retries = (int)get_edit_ll(hwnd, IDC_MAX_RETRIES);
	{
		wchar_t w[128];
		GetDlgItemTextW(hwnd, IDC_LABEL, w, 128);
		wide_to_u8(w, g_set.label, sizeof(g_set.label));
		GetDlgItemTextW(hwnd, IDC_HEADLINE, w, 128);
		wide_to_u8(w, g_set.head_line, sizeof(g_set.head_line));
	}
}

typedef struct WorkerArg {
	HWND hwnd;
	wchar_t cmd[1024];
} WorkerArg;

static DWORD WINAPI worker_proc(LPVOID arg) {
	WorkerArg *wa = (WorkerArg *)arg;
	STARTUPINFOW si;
	PROCESS_INFORMATION pi;
	SECURITY_ATTRIBUTES sa;
	HANDLE rd, wr;
	char buf[512];
	DWORD n;
	memset(&sa, 0, sizeof(sa));
	sa.nLength = sizeof(sa);
	sa.bInheritHandle = TRUE;
	CreatePipe(&rd, &wr, &sa, 0);
	SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
	memset(&si, 0, sizeof(si));
	si.cb = sizeof(si);
	si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
	si.wShowWindow = SW_HIDE;
	si.hStdOutput = wr;
	si.hStdError = wr;
	memset(&pi, 0, sizeof(pi));
	if (!CreateProcessW(NULL, wa->cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
		PostMessageW(wa->hwnd, WM_APP + 2, 1, 0);
		CloseHandle(rd); CloseHandle(wr);
		free(wa);
		return 1;
	}
	CloseHandle(wr);
	while (ReadFile(rd, buf, sizeof(buf) - 1, &n, NULL) && n > 0) {
		wchar_t *wline;
		int wn;
		buf[n] = 0;
		if (InterlockedCompareExchange(&g_abort, 0, 0)) {
			TerminateProcess(pi.hProcess, 1);
			break;
		}
		wn = MultiByteToWideChar(CP_UTF8, 0, buf, -1, NULL, 0);
		wline = (wchar_t *)malloc(wn * sizeof(wchar_t));
		MultiByteToWideChar(CP_UTF8, 0, buf, -1, wline, wn);
		/* post as heap string; UI frees */
		PostMessageW(wa->hwnd, WM_APP + 1, (buf[0] == '.' && buf[1] == '.' && buf[2] == '.') ? 1 : 0, (LPARAM)wline);
	}
	WaitForSingleObject(pi.hProcess, INFINITE);
	{
		DWORD code = 1;
		GetExitCodeProcess(pi.hProcess, &code);
		PostMessageW(wa->hwnd, WM_APP + 2, (WPARAM)code, 0);
	}
	CloseHandle(pi.hProcess);
	CloseHandle(pi.hThread);
	CloseHandle(rd);
	free(wa);
	return 0;
}

static void start_wipe(HWND hwnd) {
	WorkerArg *wa;
	wchar_t msg[512], warn[512];
	char u8warn[512];
	int i;

	if (g_busy) return;
	read_fields(hwnd);
	if (!g_set.target_id[0]) return;

	i = ListView_GetNextItem(GetDlgItem(hwnd, IDC_DRIVE_LIST), -1, LVNI_SELECTED);
	if (i >= 0 && g_drives[i].forbidden) {
		wchar_t e[128];
		u8_to_wide(g_lab.error, e, 128);
		MessageBoxW(hwnd, L"System drive cannot be wiped", e, MB_ICONERROR);
		return;
	}

	copy_str(u8warn, sizeof(u8warn), g_lab.wipe_warning);
	{
		char *p = strstr(u8warn, "%");
		wchar_t tmp[512];
		if (p) {
			*p = 0;
			u8_to_wide(u8warn, warn, 512);
			wcscat(warn, g_set.target_id);
			u8_to_wide(p + 1, tmp, 512);
			wcscat(warn, tmp);
		} else
			u8_to_wide(u8warn, warn, 512);
	}
	{
		wchar_t title[64];
		u8_to_wide(g_lab.warning, title, 64);
		if (g_set.task[0] != 'v' && g_set.task[0] != 'g')
			if (MessageBoxW(hwnd, warn, title, MB_OKCANCEL | MB_ICONWARNING) != IDOK)
				return;
	}

	if (GetFileAttributesW(g_cfg.zd_path) == INVALID_FILE_ATTRIBUTES) {
		wchar_t e[256], t[64];
		char tmp[256];
		copy_str(tmp, sizeof(tmp), g_lab.zd_not_found);
		{ char *p = strstr(tmp, "%"); if (p) *p = 0; }
		u8_to_wide(tmp, e, 256);
		wcscat(e, g_cfg.zd_path);
		u8_to_wide(g_lab.error, t, 64);
		MessageBoxW(hwnd, e, t, MB_ICONERROR);
		return;
	}

	wa = (WorkerArg *)calloc(1, sizeof(WorkerArg));
	wa->hwnd = hwnd;
	/* Build zd-win command line */
	_snwprintf(wa->cmd, 1024, L"\"%s\"", g_cfg.zd_path);
	if (g_set.task[0] == 'a') wcscat(wa->cmd, L" -a");
	else if (g_set.task[0] == 'x') wcscat(wa->cmd, L" -x");
	else if (g_set.task[0] == 'v') wcscat(wa->cmd, L" -v");
	else if (g_set.task[0] == 'g') {
		wchar_t g[64];
		_snwprintf(g, 64, L" -g %d", g_set.g_blocks);
		wcscat(wa->cmd, g);
	} else if (g_set.task[0] == 'f')
		wcscat(wa->cmd, L" -f");
	/* selective 's' = no mode flag */
	{
		wchar_t opt[128];
		if (g_set.task[0] == 's' || g_set.task[0] == 'a' || g_set.task[0] == 'x' || g_set.task[0] == 'f') {
			_snwprintf(opt, 128, L" -b %d", g_set.wipe_bs ? g_set.wipe_bs :
				(g_set.task[0] == 's' ? g_set.wipe_ssd_bs : g_set.wipe_hdd_bs));
			wcscat(wa->cmd, opt);
		}
		if (g_set.value) {
			_snwprintf(opt, 128, L" -c %02x", g_set.value);
			wcscat(wa->cmd, opt);
		}
		if (g_set.offset) {
			_snwprintf(opt, 128, L" -o %lld", (long long)g_set.offset);
			wcscat(wa->cmd, opt);
		}
		if (g_set.omit) {
			_snwprintf(opt, 128, L" -e %lld", (long long)g_set.omit);
			wcscat(wa->cmd, opt);
		}
		_snwprintf(opt, 128, L" -m %d -r %d", g_set.max_errors, g_set.max_retries);
		wcscat(wa->cmd, opt);
	}
	wcscat(wa->cmd, L" \"");
	wcscat(wa->cmd, g_set.target_id);
	wcscat(wa->cmd, L"\"");

	_snwprintf(msg, 512, L"Executing: %s", wa->cmd);
	append_info(hwnd, msg, 0);

	InterlockedExchange(&g_abort, 0);
	g_busy = 1;
	{ wchar_t a[64]; u8_to_wide(g_lab.abort, a, 64); SetDlgItemTextW(hwnd, IDC_QUIT, a); }
	EnableWindow(GetDlgItem(hwnd, IDC_START), FALSE);
	g_worker = CreateThread(NULL, 0, worker_proc, wa, 0, NULL);
}

static HWND add_label(HWND parent, const char *text, int x, int y, int w, int h) {
	wchar_t wt[256];
	u8_to_wide(text, wt, 256);
	return CreateWindowW(L"STATIC", wt, WS_CHILD | WS_VISIBLE,
		x, y, w, h, parent, NULL, g_inst, NULL);
}

static HWND add_edit(HWND parent, int id, int x, int y, int w, int h) {
	return CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
		WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
		x, y, w, h, parent, (HMENU)(INT_PTR)id, g_inst, NULL);
}

static HWND add_combo(HWND parent, int id, int x, int y, int w, int h) {
	return CreateWindowW(L"COMBOBOX", L"",
		WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | WS_VSCROLL,
		x, y, w, h, parent, (HMENU)(INT_PTR)id, g_inst, NULL);
}

static HWND add_button(HWND parent, int id, const char *text, int x, int y, int w, int h) {
	wchar_t wt[256];
	u8_to_wide(text, wt, 256);
	return CreateWindowW(L"BUTTON", wt, WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
		x, y, w, h, parent, (HMENU)(INT_PTR)id, g_inst, NULL);
}

static void layout_controls(HWND hwnd) {
	RECT rc;
	int pad = g_pad, y, row_h = 28, edit_w = 100, col_w, x0, x1, x2;
	GetClientRect(hwnd, &rc);
	col_w = (rc.right - 4 * pad) / 3;
	if (col_w < 120) col_w = 120;
	x0 = pad; x1 = pad * 2 + col_w; x2 = pad * 3 + col_w * 2;

	SetWindowPos(GetDlgItem(hwnd, IDC_DRIVE_LIST), NULL, pad, pad, rc.right - 2 * pad, 140, SWP_NOZORDER);
	y = pad + 140 + pad;

	SetWindowPos(GetDlgItem(hwnd, IDC_TASK), NULL, x0, y, rc.right - 2 * pad, 200, SWP_NOZORDER);
	y += row_h + pad / 2;

	SetWindowPos(g_lbl[LBL_WIPE_BS], NULL, x0, y, col_w - edit_w - 4, row_h, SWP_NOZORDER);
	SetWindowPos(GetDlgItem(hwnd, IDC_WIPE_BS), NULL, x0 + col_w - edit_w, y, edit_w, row_h, SWP_NOZORDER);
	SetWindowPos(g_lbl[LBL_VERIFY_BS], NULL, x1, y, col_w - edit_w - 4, row_h, SWP_NOZORDER);
	SetWindowPos(GetDlgItem(hwnd, IDC_VERIFY_BS), NULL, x1 + col_w - edit_w, y, edit_w, row_h, SWP_NOZORDER);
	SetWindowPos(g_lbl[LBL_VALUE], NULL, x2, y, col_w - edit_w - 4, row_h, SWP_NOZORDER);
	SetWindowPos(GetDlgItem(hwnd, IDC_VALUE), NULL, x2 + col_w - edit_w, y, edit_w, row_h, SWP_NOZORDER);
	y += row_h + pad / 2;

	SetWindowPos(g_lbl[LBL_OFFSET], NULL, x0, y, col_w - edit_w - 4, row_h, SWP_NOZORDER);
	SetWindowPos(GetDlgItem(hwnd, IDC_OFFSET), NULL, x0 + col_w - edit_w, y, edit_w, row_h, SWP_NOZORDER);
	SetWindowPos(g_lbl[LBL_OMIT], NULL, x1, y, col_w - edit_w - 4, row_h, SWP_NOZORDER);
	SetWindowPos(GetDlgItem(hwnd, IDC_OMIT), NULL, x1 + col_w - edit_w, y, edit_w, row_h, SWP_NOZORDER);
	SetWindowPos(g_lbl[LBL_G_BLOCKS], NULL, x2, y, col_w - edit_w - 4, row_h, SWP_NOZORDER);
	SetWindowPos(GetDlgItem(hwnd, IDC_G_BLOCKS), NULL, x2 + col_w - edit_w, y, edit_w, row_h, SWP_NOZORDER);
	y += row_h + pad / 2;

	SetWindowPos(g_lbl[LBL_MAX_ERR], NULL, x0, y, col_w - edit_w - 4, row_h, SWP_NOZORDER);
	SetWindowPos(GetDlgItem(hwnd, IDC_MAX_ERRORS), NULL, x0 + col_w - edit_w, y, edit_w, row_h, SWP_NOZORDER);
	SetWindowPos(g_lbl[LBL_MAX_RET], NULL, x1, y, col_w - edit_w - 4, row_h, SWP_NOZORDER);
	SetWindowPos(GetDlgItem(hwnd, IDC_MAX_RETRIES), NULL, x1 + col_w - edit_w, y, edit_w, row_h, SWP_NOZORDER);
	SetWindowPos(g_lbl[LBL_LABEL], NULL, x2, y, col_w - edit_w - 4, row_h, SWP_NOZORDER);
	SetWindowPos(GetDlgItem(hwnd, IDC_LABEL), NULL, x2 + col_w - edit_w, y, edit_w, row_h, SWP_NOZORDER);
	y += row_h + pad / 2;

	SetWindowPos(GetDlgItem(hwnd, IDC_CREATE), NULL, x0, y, col_w, 200, SWP_NOZORDER);
	SetWindowPos(GetDlgItem(hwnd, IDC_FS), NULL, x1, y, col_w, 200, SWP_NOZORDER);
	y += row_h + pad / 2;

	SetWindowPos(g_lbl[LBL_HEAD], NULL, x0, y, 100, row_h, SWP_NOZORDER);
	SetWindowPos(GetDlgItem(hwnd, IDC_HEADLINE), NULL, x0 + 100, y, rc.right - x0 - 100 - pad, row_h, SWP_NOZORDER);
	y += row_h + pad / 2;

	SetWindowPos(GetDlgItem(hwnd, IDC_START), NULL, rc.right - pad - 220, y, 220, row_h + 4, SWP_NOZORDER);
	y += row_h + pad;

	SetWindowPos(GetDlgItem(hwnd, IDC_INFO), NULL, pad, y, rc.right - 2 * pad,
		rc.bottom - y - row_h - 2 * pad > 80 ? rc.bottom - y - row_h - 2 * pad : 80, SWP_NOZORDER);
	y = rc.bottom - row_h - pad;
	SetWindowPos(g_lbl[LBL_LANG], NULL, x0, y, 80, row_h, SWP_NOZORDER);
	SetWindowPos(GetDlgItem(hwnd, IDC_LANG), NULL, x0 + 80, y, 120, 200, SWP_NOZORDER);
	SetWindowPos(GetDlgItem(hwnd, IDC_SHUTDOWN), NULL, x1, y, col_w, row_h, SWP_NOZORDER);
	SetWindowPos(GetDlgItem(hwnd, IDC_QUIT), NULL, rc.right - pad - 120, y, 120, row_h, SWP_NOZORDER);
}

static void create_controls(HWND hwnd) {
	HWND lv;
	LVCOLUMNW col;
	INITCOMMONCONTROLSEX icc;
	icc.dwSize = sizeof(icc);
	icc.dwICC = ICC_LISTVIEW_CLASSES;
	InitCommonControlsEx(&icc);

	lv = CreateWindowExW(WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
		WS_CHILD | WS_VISIBLE | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS,
		0, 0, 100, 100, hwnd, (HMENU)IDC_DRIVE_LIST, g_inst, NULL);
	ListView_SetExtendedListViewStyle(lv, LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES);
	memset(&col, 0, sizeof(col));
	col.mask = LVCF_TEXT | LVCF_WIDTH;
	col.pszText = L"Device"; col.cx = GUI.tree_id * 10; ListView_InsertColumn(lv, 0, &col);
	col.pszText = L"Info"; col.cx = GUI.tree_info * 12; ListView_InsertColumn(lv, 1, &col);
	col.pszText = L"Size"; col.cx = GUI.tree_size * 10; ListView_InsertColumn(lv, 2, &col);

	g_lbl[LBL_WIPE_BS] = add_label(hwnd, g_lab.wipe_blocksize, 0, 0, 80, 24);
	g_lbl[LBL_VERIFY_BS] = add_label(hwnd, g_lab.verify_blocksize, 0, 0, 80, 24);
	g_lbl[LBL_VALUE] = add_label(hwnd, g_lab.value, 0, 0, 80, 24);
	g_lbl[LBL_OFFSET] = add_label(hwnd, g_lab.offset, 0, 0, 80, 24);
	g_lbl[LBL_OMIT] = add_label(hwnd, g_lab.omit, 0, 0, 80, 24);
	g_lbl[LBL_G_BLOCKS] = add_label(hwnd, g_lab.g_blocks, 0, 0, 80, 24);
	g_lbl[LBL_MAX_ERR] = add_label(hwnd, g_lab.max_errors, 0, 0, 80, 24);
	g_lbl[LBL_MAX_RET] = add_label(hwnd, g_lab.max_retries, 0, 0, 80, 24);
	g_lbl[LBL_LABEL] = add_label(hwnd, g_lab.label, 0, 0, 80, 24);
	g_lbl[LBL_HEAD] = add_label(hwnd, g_lab.head_line, 0, 0, 80, 24);
	g_lbl[LBL_LANG] = add_label(hwnd, g_lab.language, 0, 0, 80, 24);

	add_combo(hwnd, IDC_TASK, 0, 0, 100, 200);
	add_edit(hwnd, IDC_WIPE_BS, 0, 0, 80, 24);
	add_edit(hwnd, IDC_VERIFY_BS, 0, 0, 80, 24);
	add_edit(hwnd, IDC_VALUE, 0, 0, 80, 24);
	add_edit(hwnd, IDC_OFFSET, 0, 0, 80, 24);
	add_edit(hwnd, IDC_OMIT, 0, 0, 80, 24);
	add_edit(hwnd, IDC_G_BLOCKS, 0, 0, 80, 24);
	add_edit(hwnd, IDC_MAX_ERRORS, 0, 0, 80, 24);
	add_edit(hwnd, IDC_MAX_RETRIES, 0, 0, 80, 24);
	add_combo(hwnd, IDC_CREATE, 0, 0, 100, 200);
	add_combo(hwnd, IDC_FS, 0, 0, 100, 200);
	add_edit(hwnd, IDC_LABEL, 0, 0, 80, 24);
	add_edit(hwnd, IDC_HEADLINE, 0, 0, 200, 24);
	add_button(hwnd, IDC_START, g_lab.select_target, 0, 0, 200, 28);
	EnableWindow(GetDlgItem(hwnd, IDC_START), FALSE);
	CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
		WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY,
		0, 0, 100, 100, hwnd, (HMENU)IDC_INFO, g_inst, NULL);
	add_combo(hwnd, IDC_LANG, 0, 0, 100, 200);
	{
		wchar_t wt[128];
		u8_to_wide(g_lab.shutdown, wt, 128);
		CreateWindowW(L"BUTTON", wt, WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
			0, 0, 160, 24, hwnd, (HMENU)IDC_SHUTDOWN, g_inst, NULL);
	}
	add_button(hwnd, IDC_QUIT, g_lab.quit, 0, 0, 100, 28);

	fill_combos(hwnd);
	sync_fields(hwnd);
	refresh_drives(hwnd);
	SetTimer(hwnd, IDC_TIMER_REFRESH, g_cfg.refresh_ms, NULL);
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
	switch (msg) {
	case WM_CREATE:
		create_controls(hwnd);
		layout_controls(hwnd);
		return 0;
	case WM_SIZE:
		layout_controls(hwnd);
		return 0;
	case WM_TIMER:
		if (wParam == IDC_TIMER_REFRESH && !g_busy)
			refresh_drives(hwnd);
		return 0;
	case WM_COMMAND:
		switch (LOWORD(wParam)) {
		case IDC_START:
			start_wipe(hwnd);
			break;
		case IDC_QUIT:
			if (g_busy) {
				wchar_t t[64], m[256];
				u8_to_wide(g_lab.warning, t, 64);
				u8_to_wide(g_lab.abort_warning, m, 256);
				if (MessageBoxW(hwnd, m, t, MB_OKCANCEL | MB_ICONWARNING) == IDOK)
					InterlockedExchange(&g_abort, 1);
			} else
				DestroyWindow(hwnd);
			break;
		case IDC_TASK:
			if (HIWORD(wParam) == CBN_SELCHANGE) {
				read_fields(hwnd);
				sync_fields(hwnd);
			}
			break;
		case IDC_LANG:
			if (HIWORD(wParam) == CBN_SELCHANGE) {
				int i = (int)SendDlgItemMessageW(hwnd, IDC_LANG, CB_GETCURSEL, 0, 0);
				if (i >= 0 && i < g_cfg.nlang) {
					load_labels(g_cfg.lang_names[i]);
					MessageBoxW(hwnd, L"Restart application to apply language change fully.", L"Wiper", MB_OK | MB_ICONINFORMATION);
				}
			}
			break;
		}
		return 0;
	case WM_NOTIFY: {
		NMHDR *nm = (NMHDR *)lParam;
		if (nm->idFrom == IDC_DRIVE_LIST && nm->code == LVN_ITEMCHANGED) {
			NMLISTVIEW *lv = (NMLISTVIEW *)lParam;
			if ((lv->uNewState & LVIS_SELECTED) && lv->iItem >= 0 && lv->iItem < g_ndrives) {
				wchar_t btn[256], tmpl[128];
				if (g_drives[lv->iItem].forbidden) {
					g_set.target_id[0] = 0;
					u8_to_wide(g_lab.select_target, btn, 256);
					SetDlgItemTextW(hwnd, IDC_START, btn);
					EnableWindow(GetDlgItem(hwnd, IDC_START), FALSE);
				} else {
					wcsncpy(g_set.target_id, g_drives[lv->iItem].id, 63);
					u8_to_wide((g_set.task[0] == 'v' || g_set.task[0] == 'g') ? g_lab.verify : g_lab.wipe, tmpl, 128);
					{ wchar_t *p = wcschr(tmpl, L'%');
					  if (p) {
						*p = 0;
						_snwprintf(btn, 256, L"%s%s%s", tmpl, g_set.target_id, p + 1);
					  } else
						wcsncpy(btn, tmpl, 255);
					}
					SetDlgItemTextW(hwnd, IDC_START, btn);
					EnableWindow(GetDlgItem(hwnd, IDC_START), TRUE);
				}
			}
		}
		return 0;
	}
	case WM_APP + 1: {	/* stdout line */
		wchar_t *line = (wchar_t *)lParam;
		int replace = (int)wParam;
		if (line) {
			/* trim CR */
			wchar_t *p = wcschr(line, L'\r'); if (p) *p = 0;
			p = wcschr(line, L'\n'); if (p) *p = 0;
			append_info(hwnd, line, replace);
			free(line);
		}
		return 0;
	}
	case WM_APP + 2: {	/* worker done */
		DWORD code = (DWORD)wParam;
		wchar_t t[64], m[128];
		g_busy = 0;
		g_worker = NULL;
		u8_to_wide(g_lab.quit, m, 128);
		SetDlgItemTextW(hwnd, IDC_QUIT, m);
		EnableWindow(GetDlgItem(hwnd, IDC_START), g_set.target_id[0] != 0);
		if (InterlockedCompareExchange(&g_abort, 0, 0)) {
			u8_to_wide(g_lab.info, t, 64);
			u8_to_wide(g_lab.aborted_by_user, m, 128);
			MessageBoxW(hwnd, m, t, MB_OK | MB_ICONINFORMATION);
		} else if (code == 0) {
			u8_to_wide(g_lab.info, t, 64);
			u8_to_wide(g_lab.finished, m, 128);
			append_info(hwnd, m, 0);
			if (IsDlgButtonChecked(hwnd, IDC_SHUTDOWN) == BST_CHECKED)
				ShellExecuteW(NULL, L"open", L"shutdown", L"/s /t 60", NULL, SW_HIDE);
		} else {
			u8_to_wide(g_lab.error, t, 64);
			_snwprintf(m, 128, L"Process exited with code %lu", (unsigned long)code);
			MessageBoxW(hwnd, m, t, MB_OK | MB_ICONERROR);
		}
		InterlockedExchange(&g_abort, 0);
		return 0;
	}
	case WM_DESTROY:
		KillTimer(hwnd, IDC_TIMER_REFRESH);
		PostQuitMessage(0);
		return 0;
	}
	return DefWindowProcW(hwnd, msg, wParam, lParam);
}

int WINAPI wWinMain(HINSTANCE hi, HINSTANCE hp, LPWSTR cmd, int show) {
	WNDCLASSW wc;
	MSG msg;
	wchar_t title[128];
	(void)hp; (void)cmd;

	g_inst = hi;
	InitCommonControls();

	if (load_config() != 0) return 1;
	defaults_settings();
	if (load_labels(g_cfg.default_lang) != 0) {
		MessageBoxW(NULL, L"Could not load labels TOML", L"Wiper", MB_ICONERROR);
		return 1;
	}

	{ BOOL elevated = FALSE;
	  HANDLE tok = NULL;
	  if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) {
		TOKEN_ELEVATION elev;
		DWORD sz = sizeof(elev);
		if (GetTokenInformation(tok, TokenElevation, &elev, sizeof(elev), &sz))
			elevated = elev.TokenIsElevated;
		CloseHandle(tok);
	  }
	  if (!elevated) {
		wchar_t e[256], t[64];
		char tmp[256];
		copy_str(tmp, sizeof(tmp), g_lab.admin_required);
		{ char *p = strstr(tmp, "%"); if (p) { *p = 0; } }
		u8_to_wide(tmp, e, 256);
		wcscat(e, L"Wiper");
		u8_to_wide(g_lab.error, t, 64);
		MessageBoxW(NULL, e, t, MB_ICONERROR);
		return 1;
	  }
	}

	memset(&wc, 0, sizeof(wc));
	wc.lpfnWndProc = WndProc;
	wc.hInstance = hi;
	wc.hCursor = LoadCursor(NULL, IDC_ARROW);
	wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
	wc.lpszClassName = L"WiperMainWnd";
	wc.hIcon = LoadIcon(NULL, IDI_APPLICATION);
	RegisterClassW(&wc);

	_snwprintf(title, 128, L"Wiper v%S", VERSION);
	g_hwnd = CreateWindowExW(0, L"WiperMainWnd", title,
		WS_OVERLAPPEDWINDOW | WS_VISIBLE,
		CW_USEDEFAULT, CW_USEDEFAULT,
		(int)(900 * GUI.min_width_factor), (int)(700 * GUI.min_height_factor + 400),
		NULL, NULL, hi, NULL);
	ShowWindow(g_hwnd, show);
	UpdateWindow(g_hwnd);

	while (GetMessageW(&msg, NULL, 0, 0) > 0) {
		TranslateMessage(&msg);
		DispatchMessageW(&msg);
	}
	return (int)msg.wParam;
}
