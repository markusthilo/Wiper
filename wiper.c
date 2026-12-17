/* wiper.c — Windows GUI for Wiper (MinGW-w64)
 * Author: Markus Thilo <markus.thilo@gmail.com>
 * License: MIT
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

const char *VERSION = "1.0.0_Beta_2026-12-01";

/* ---- Hardcoded GUI defs (formerly gui.json) ---- */
typedef struct GuiDefs {
	const char *appicon;
	int pad_factor;
	int row_weights[10];
	int row_min_heights[10];
	int column_weights[2];
	int column_min_widths[2];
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
	.appicon = "appicon.ico",
	.pad_factor = 1,
	.row_weights = {1, 0, 0, 0, 0, 0, 0, 0, 1, 0},
	.row_min_heights = {10, 0, 0, 0, 0, 0, 0, 0, 0, 0},
	.column_weights = {1, 1},
	.column_min_widths = {20, 20},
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
	IDC_TASK, IDC_WIPE_BS, IDC_VERIFY_BS,
	IDC_OFFSET, IDC_OMIT, IDC_G_BLOCKS, IDC_MAX_ERRORS, IDC_MAX_RETRIES,
	IDC_CREATE, IDC_FS, IDC_LABEL, IDC_HEADLINE,
	IDC_START, IDC_LANG, IDC_SHUTDOWN, IDC_QUIT,
	IDC_INFO, IDC_TIMER_REFRESH = 2001
};

#define MAX_DRIVES 256
#define MAX_PATH_U 512
#define MAX_LABEL_LANG 16
#define MAX_TASK 16
#define IDI_APPICON 101
#define DRIVE_LIST_H 200
#define DRIVE_COL_ID_W 200
#define DRIVE_COL_SIZE_W 100
#define ROW_H 26
#define EDIT_MIN_W 80
#define LBL_MIN_W 140
#define INFO_MIN_H 72
#define MIN_CLIENT_W 700
#define MIN_CLIENT_H 560
#define CLR_DISABLED_FG RGB(140, 140, 140)
#define WIPER_ABORT_CODE 0xAB0Eu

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
	char aborted[64];
	char log_head[512];
	char executing[128];
	char running_diskpart[64];
	char assign_error[128];
	char verification[64];
	char verification_passed[64];
	char additional_verify[128];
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
	int wipe_ssd_bs, wipe_hdd_bs, verify_bs;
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
	int number;		/* PHYSICALDRIVE index */
	int is_physical;	/* 1 = physical disk (selectable), 0 = volume (display only) */
	int parent_row;		/* for volumes: list row of parent physical */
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
static HFONT g_ui_font;
enum {
	LBL_WIPE_BS = 0, LBL_VERIFY_BS, LBL_OFFSET, LBL_OMIT, LBL_G_BLOCKS,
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
	g_cfg.default_wipe_hdd_bs = (int)toml_int_def(tab, "default_wipe_hdd_bs", 4096);
	g_cfg.default_verify_bs = (int)toml_int_def(tab, "default_verify_bs", 65536);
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

	/* Portable defaults: everything required lives next to wiper.exe */
	if (!g_cfg.zd_path[0])
		path_join(g_cfg.zd_path, MAX_PATH_U, g_cfg.app_dir, L"zd-win.exe");
	if (!g_cfg.labels_dir[0])
		wcsncpy(g_cfg.labels_dir, g_cfg.app_dir, MAX_PATH_U - 1);
	if (!g_cfg.local_path[0]) {
		wchar_t home[MAX_PATH_U];
		GetEnvironmentVariableW(L"USERPROFILE", home, MAX_PATH_U);
		path_join(g_cfg.local_path, MAX_PATH_U, home, L"AppData\\Local\\Wiper");
	}
	/* Prefer the exe directory as CWD so relative paths stay inside the package */
	SetCurrentDirectoryW(g_cfg.app_dir);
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
	LGET(aborted, "Process was aborted");
	LGET(log_head, "Used software: %\n");
	LGET(executing, "Executing: %");
	LGET(running_diskpart, "Running diskpart");
	LGET(assign_error, "Unable to assign new partition to drive %");
	LGET(verification, "Verification");
	LGET(verification_passed, "Verification passed");
	LGET(additional_verify, "A verification pass is pending and will take additional time");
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

/* Map volume letter -> physical disk number; -1 if unknown */
static int volume_disk_number(wchar_t letter) {
	wchar_t path[16];
	HANDLE h;
	BYTE buf[256];
	VOLUME_DISK_EXTENTS *ext = (VOLUME_DISK_EXTENTS *)buf;
	DWORD ret;
	_snwprintf(path, 16, L"\\\\.\\%c:", letter);
	h = CreateFileW(path, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
	if (h == INVALID_HANDLE_VALUE) return -1;
	memset(buf, 0, sizeof(buf));
	if (!DeviceIoControl(h, IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS, NULL, 0, buf, sizeof(buf), &ret, NULL)
		|| ext->NumberOfDiskExtents < 1) {
		CloseHandle(h);
		return -1;
	}
	CloseHandle(h);
	return (int)ext->Extents[0].DiskNumber;
}

static int is_system_physical(int num) {
	wchar_t sysdir[MAX_PATH_U];
	GetSystemDirectoryW(sysdir, MAX_PATH_U);
	if (!sysdir[0]) return 0;
	return volume_disk_number(sysdir[0]) == num;
}

/* Product / bus info for a physical disk handle */
static void disk_detail_string(HANDLE h, int num, wchar_t *out, int n) {
	BYTE buf[sizeof(STORAGE_DEVICE_DESCRIPTOR) + 1024];
	STORAGE_PROPERTY_QUERY query;
	STORAGE_DEVICE_DESCRIPTOR *desc = (STORAGE_DEVICE_DESCRIPTOR *)buf;
	DWORD ret = 0;
	wchar_t bus[32] = L"Disk";
	char product[128] = "";
	memset(&query, 0, sizeof(query));
	memset(buf, 0, sizeof(buf));
	query.PropertyId = StorageDeviceProperty;
	query.QueryType = PropertyStandardQuery;
	if (DeviceIoControl(h, IOCTL_STORAGE_QUERY_PROPERTY, &query, sizeof(query), buf, sizeof(buf), &ret, NULL)) {
		switch (desc->BusType) {
			case BusTypeAta: wcscpy(bus, L"ATA"); break;
			case BusTypeSata: wcscpy(bus, L"SATA"); break;
			case BusTypeNvme: wcscpy(bus, L"NVMe"); break;
			case BusTypeUsb: wcscpy(bus, L"USB"); break;
			case BusTypeScsi: wcscpy(bus, L"SCSI"); break;
			case BusTypeSas: wcscpy(bus, L"SAS"); break;
			default: break;
		}
		if (desc->ProductIdOffset && desc->ProductIdOffset < sizeof(buf)) {
			strncpy(product, (char *)buf + desc->ProductIdOffset, sizeof(product) - 1);
			/* trim trailing spaces */
			{ int i = (int)strlen(product); while (i > 0 && product[i - 1] == ' ') product[--i] = 0; }
		}
	}
	if (product[0]) {
		wchar_t wp[128];
		MultiByteToWideChar(CP_ACP, 0, product, -1, wp, 128);
		_snwprintf(out, n, L"%s, %s", wp, bus);
	} else
		_snwprintf(out, n, L"Physical drive %d, %s", num, bus);
	out[n - 1] = 0;
}

static void insert_drive_row(HWND lv, int row) {
	LVITEMW item;
	memset(&item, 0, sizeof(item));
	item.mask = LVIF_TEXT | LVIF_PARAM;
	item.iItem = row;
	item.pszText = g_drives[row].id;
	item.lParam = row;
	ListView_InsertItem(lv, &item);
	ListView_SetItemText(lv, row, 1, g_drives[row].info);
	ListView_SetItemText(lv, row, 2, g_drives[row].size);
}

static void resize_drive_columns(HWND lv) {
	RECT rc;
	int info_w;
	GetClientRect(lv, &rc);
	info_w = rc.right - DRIVE_COL_ID_W - DRIVE_COL_SIZE_W - 4;
	if (info_w < 80) info_w = 80;
	ListView_SetColumnWidth(lv, 0, DRIVE_COL_ID_W);
	ListView_SetColumnWidth(lv, 1, info_w);
	ListView_SetColumnWidth(lv, 2, DRIVE_COL_SIZE_W);
}

/* Update start button / target from a physical drive row; keep ListView highlight. */
static void apply_drive_selection(HWND hwnd, int row) {
	wchar_t btn[256], tmpl[128];
	if (row < 0 || row >= g_ndrives || !g_drives[row].is_physical) {
		g_set.target_id[0] = 0;
		u8_to_wide(g_lab.select_target, btn, 256);
		SetDlgItemTextW(hwnd, IDC_START, btn);
		EnableWindow(GetDlgItem(hwnd, IDC_START), FALSE);
		return;
	}
	if (g_drives[row].forbidden) {
		g_set.target_id[0] = 0;
		u8_to_wide(g_lab.select_target, btn, 256);
		SetDlgItemTextW(hwnd, IDC_START, btn);
		EnableWindow(GetDlgItem(hwnd, IDC_START), FALSE);
		return;
	}
	wcsncpy(g_set.target_id, g_drives[row].id, 63);
	g_set.target_id[63] = 0;
	u8_to_wide((g_set.task[0] == 'v' || g_set.task[0] == 'g') ? g_lab.verify : g_lab.wipe, tmpl, 128);
	{
		wchar_t *p = wcschr(tmpl, L'%');
		if (p) {
			*p = 0;
			_snwprintf(btn, 256, L"%s%s%s", tmpl, g_set.target_id, p + 1);
		} else
			wcsncpy(btn, tmpl, 255);
	}
	SetDlgItemTextW(hwnd, IDC_START, btn);
	EnableWindow(GetDlgItem(hwnd, IDC_START), TRUE);
}

static void select_drive_row(HWND hwnd, int row) {
	HWND lv = GetDlgItem(hwnd, IDC_DRIVE_LIST);
	int cur;
	if (row < 0 || row >= g_ndrives) return;
	cur = ListView_GetNextItem(lv, -1, LVNI_SELECTED);
	if (cur != row) {
		if (cur >= 0)
			ListView_SetItemState(lv, cur, 0, LVIS_SELECTED | LVIS_FOCUSED);
		ListView_SetItemState(lv, row, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
	} else
		ListView_SetItemState(lv, row, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
	ListView_EnsureVisible(lv, row, FALSE);
	apply_drive_selection(hwnd, row);
}

static void refresh_drives(HWND hwnd) {
	HWND lv = GetDlgItem(hwnd, IDC_DRIVE_LIST);
	int i, disk;
	wchar_t letters[256];
	wchar_t keep_id[64] = L"";
	int phys_row[MAX_DRIVES];
	int nphys = 0;

	/* Keep highlight across refresh */
	{
		int sel = ListView_GetNextItem(lv, -1, LVNI_SELECTED);
		if (sel >= 0 && sel < g_ndrives && g_drives[sel].is_physical)
			wcsncpy(keep_id, g_drives[sel].id, 63);
		else if (g_set.target_id[0])
			wcsncpy(keep_id, g_set.target_id, 63);
		keep_id[63] = 0;
	}

	ListView_DeleteAllItems(lv);
	g_ndrives = 0;
	for (i = 0; i < MAX_DRIVES; i++) phys_row[i] = -1;

	/* Physical disks */
	for (disk = 0; disk < 64 && g_ndrives < MAX_DRIVES - 32; disk++) {
		wchar_t path[64];
		HANDLE h;
		DISK_GEOMETRY_EX dge;
		DWORD ret;
		_snwprintf(path, 64, L"\\\\.\\PHYSICALDRIVE%d", disk);
		h = CreateFileW(path, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
		if (h == INVALID_HANDLE_VALUE) {
			if (disk > 8 && nphys > 0) break;
			continue;
		}
		memset(&dge, 0, sizeof(dge));
		if (!DeviceIoControl(h, IOCTL_DISK_GET_DRIVE_GEOMETRY_EX, NULL, 0, &dge, sizeof(dge), &ret, NULL)) {
			CloseHandle(h);
			continue;
		}
		wcsncpy(g_drives[g_ndrives].id, path, 63);
		g_drives[g_ndrives].id[63] = 0;
		g_drives[g_ndrives].number = disk;
		g_drives[g_ndrives].is_physical = 1;
		g_drives[g_ndrives].parent_row = -1;
		g_drives[g_ndrives].forbidden = is_system_physical(disk);
		disk_detail_string(h, disk, g_drives[g_ndrives].info, 256);
		if (g_drives[g_ndrives].forbidden)
			wcsncat(g_drives[g_ndrives].info, L" [system]", 255 - wcslen(g_drives[g_ndrives].info));
		format_size((ULONGLONG)dge.DiskSize.QuadPart, g_drives[g_ndrives].size, 64);
		CloseHandle(h);
		phys_row[disk] = g_ndrives;
		insert_drive_row(lv, g_ndrives);
		g_ndrives++;
		nphys++;
	}

	/* Volumes under their physical parents */
	if (GetLogicalDriveStringsW(256, letters)) {
		wchar_t *p = letters;
		while (*p && g_ndrives < MAX_DRIVES) {
			int dnum;
			wchar_t root[8], label[64] = L"", fsname[32] = L"";
			ULARGE_INTEGER total, freeb;
			DWORD serial, maxc, flags;
			int parent;

			if (p[1] != L':' || (p[2] != L'\\' && p[2] != 0)) { p += wcslen(p) + 1; continue; }
			dnum = volume_disk_number(p[0]);
			if (dnum < 0 || dnum >= MAX_DRIVES || phys_row[dnum] < 0) {
				p += wcslen(p) + 1;
				continue;
			}
			parent = phys_row[dnum];
			_snwprintf(root, 8, L"%c:\\", p[0]);
			GetVolumeInformationW(root, label, 64, &serial, &maxc, &flags, fsname, 32);
			total.QuadPart = 0;
			GetDiskFreeSpaceExW(root, NULL, &total, &freeb);

			_snwprintf(g_drives[g_ndrives].id, 64, L"    %c:", p[0]);
			g_drives[g_ndrives].number = dnum;
			g_drives[g_ndrives].is_physical = 0;
			g_drives[g_ndrives].parent_row = parent;
			g_drives[g_ndrives].forbidden = 1;	/* volumes not selectable as wipe target */
			{
				wchar_t parts[256] = L"";
				if (label[0]) { wcscat(parts, label); wcscat(parts, L", "); }
				if (fsname[0]) wcscat(parts, fsname);
				else wcscat(parts, L"volume");
				_snwprintf(g_drives[g_ndrives].info, 256, L"%s", parts);
			}
			if (total.QuadPart)
				format_size(total.QuadPart, g_drives[g_ndrives].size, 64);
			else
				wcsncpy(g_drives[g_ndrives].size, L"", 63);

			/* Insert volume row immediately after parent block: append for simplicity */
			insert_drive_row(lv, g_ndrives);
			g_ndrives++;
			p += wcslen(p) + 1;
		}
	}

	/* Re-order: each physical disk followed by its volumes */
	{
		DriveInfo tmp[MAX_DRIVES];
		int n = 0, row;
		for (disk = 0; disk < 64; disk++) {
			int prow = phys_row[disk];
			int phys_at;
			if (prow < 0) continue;
			phys_at = n;
			tmp[n] = g_drives[prow];
			tmp[n].parent_row = -1;
			n++;
			for (row = 0; row < g_ndrives; row++) {
				if (!g_drives[row].is_physical && g_drives[row].number == disk && n < MAX_DRIVES) {
					tmp[n] = g_drives[row];
					tmp[n].parent_row = phys_at;
					n++;
				}
			}
		}
		ListView_DeleteAllItems(lv);
		memcpy(g_drives, tmp, sizeof(DriveInfo) * (size_t)n);
		g_ndrives = n;
		for (row = 0; row < g_ndrives; row++)
			insert_drive_row(lv, row);
	}

	/* Restore previous physical selection (leave highlight marked) */
	if (keep_id[0]) {
		int row;
		for (row = 0; row < g_ndrives; row++) {
			if (g_drives[row].is_physical && wcscmp(g_drives[row].id, keep_id) == 0) {
				select_drive_row(hwnd, row);
				break;
			}
		}
	}
	resize_drive_columns(lv);
}

static void append_info(HWND hwnd, const wchar_t *line, int replace_last) {
	HWND ed = GetDlgItem(hwnd, IDC_INFO);
	int len = GetWindowTextLengthW(ed);
	if (replace_last && len > 0) {
		int line_idx = (int)SendMessageW(ed, EM_LINEFROMCHAR, (WPARAM)len, 0);
		int start = (int)SendMessageW(ed, EM_LINEINDEX, (WPARAM)line_idx, 0);
		/* If caret sits on an empty trailing line after \r\n, remove previous line */
		if (start == len && line_idx > 0) {
			start = (int)SendMessageW(ed, EM_LINEINDEX, (WPARAM)(line_idx - 1), 0);
		}
		if (start < 0) start = 0;
		SendMessageW(ed, EM_SETSEL, start, len);
		SendMessageW(ed, EM_REPLACESEL, FALSE, (LPARAM)L"");
		len = GetWindowTextLengthW(ed);
	}
	SendMessageW(ed, EM_SETSEL, len, len);
	SendMessageW(ed, EM_REPLACESEL, FALSE, (LPARAM)line);
	SendMessageW(ed, EM_REPLACESEL, FALSE, (LPARAM)L"\r\n");
	len = GetWindowTextLengthW(ed);
	SendMessageW(ed, EM_SETSEL, len, len);
	SendMessageW(ed, EM_SCROLLCARET, 0, 0);
	SendMessageW(ed, WM_VSCROLL, SB_BOTTOM, 0);
}

static void ui_echo(HWND hwnd, const wchar_t *line, int replace_last) {
	PostMessageW(hwnd, WM_APP + 1, (WPARAM)replace_last, (LPARAM)_wcsdup(line));
}

static void ui_echo_u8(HWND hwnd, const char *line, int replace_last) {
	wchar_t w[1024];
	u8_to_wide(line, w, 1024);
	ui_echo(hwnd, w, replace_last);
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

static void vcenter_edit(HWND ed);

static void set_edit_int(HWND hwnd, int id, long long v) {
	wchar_t buf[64];
	_snwprintf(buf, 64, L"%lld", v);
	SetDlgItemTextW(hwnd, id, buf);
}

static void sync_fields(HWND hwnd) {
	static const int entry_ids[] = {
		IDC_WIPE_BS, IDC_VERIFY_BS, IDC_OFFSET, IDC_OMIT,
		IDC_G_BLOCKS, IDC_MAX_ERRORS, IDC_MAX_RETRIES, IDC_LABEL, IDC_HEADLINE
	};
	int i;
	int wipe_bs = (g_set.task[0] == 's' || g_set.task[0] == 'f') ? g_set.wipe_ssd_bs : g_set.wipe_hdd_bs;
	set_edit_int(hwnd, IDC_WIPE_BS, wipe_bs);
	set_edit_int(hwnd, IDC_VERIFY_BS, g_set.verify_bs);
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
	/* Re-apply after SetWindowText (can reset formatting rect) */
	for (i = 0; i < (int)(sizeof(entry_ids) / sizeof(entry_ids[0])); i++)
		vcenter_edit(GetDlgItem(hwnd, entry_ids[i]));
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
		if (bs > 16777216) bs = 16777216;	/* 16 MiB, match zd MAX_BS */
		bs = (bs / 4096) * 4096;
		if (g_set.task[0] == 's' || g_set.task[0] == 'f') g_set.wipe_ssd_bs = bs; else g_set.wipe_hdd_bs = bs;
		g_set.wipe_bs = bs;
	}
	g_set.verify_bs = (int)get_edit_ll(hwnd, IDC_VERIFY_BS);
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
	wchar_t target_id[64];
	char task[8];
	char create[16];
	char fs[16];
	char label[64];
	char head_line[256];
	int wipe_bs, verify_bs, g_blocks, max_errors, max_retries;
	long long offset, omit;
	wchar_t old_letters[32][4];
	int n_old;
	wchar_t log_path[MAX_PATH_U];
	wchar_t assigned[8];
} WorkerArg;

static int physical_num_from_id(const wchar_t *id) {
	const wchar_t *p = wcsstr(id, L"PHYSICALDRIVE");
	if (!p) return -1;
	return _wtoi(p + 13);
}

static void collect_old_letters(WorkerArg *wa) {
	wchar_t letters[256];
	int disk = physical_num_from_id(wa->target_id);
	wa->n_old = 0;
	if (disk < 0 || !GetLogicalDriveStringsW(256, letters)) return;
	{
		wchar_t *p = letters;
		while (*p && wa->n_old < 32) {
			if (p[1] == L':' && volume_disk_number(p[0]) == disk) {
				wa->old_letters[wa->n_old][0] = p[0];
				wa->old_letters[wa->n_old][1] = L':';
				wa->old_letters[wa->n_old][2] = 0;
				wa->n_old++;
			}
			p += wcslen(p) + 1;
		}
	}
}

static int letter_free(wchar_t letter) {
	wchar_t root[8];
	DWORD mask = GetLogicalDrives();
	if (letter < L'A' || letter > L'Z') return 0;
	if (mask & (1u << (letter - L'A'))) return 0;
	_snwprintf(root, 8, L"%c:\\", letter);
	return GetFileAttributesW(root) == INVALID_FILE_ATTRIBUTES;
}

static void pick_volume_letter(WorkerArg *wa, wchar_t *out, int n) {
	int i;
	wchar_t c;
	out[0] = 0;
	for (i = 0; i < wa->n_old; i++) {
		wchar_t root[8];
		_snwprintf(root, 8, L"%c:\\", wa->old_letters[i][0]);
		if (GetFileAttributesW(root) == INVALID_FILE_ATTRIBUTES) {
			wcsncpy(out, wa->old_letters[i], (size_t)n - 1);
			out[n - 1] = 0;
			return;
		}
	}
	for (c = L'D'; c <= L'Z'; c++) {
		if (letter_free(c)) {
			_snwprintf(out, n, L"%c:", c);
			return;
		}
	}
}

static void log_write(FILE *fp, const char *line) {
	SYSTEMTIME st;
	if (!fp || !line || !line[0]) return;
	GetLocalTime(&st);
	fprintf(fp, "%04d-%02d-%02d %02d:%02d:%02d INFO: %s\n",
		st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, line);
	fflush(fp);
}

static void make_log_path(wchar_t *out, int n) {
	char name[128], stamp[32];
	SYSTEMTIME st;
	wchar_t wname[128];
	GetLocalTime(&st);
	_snprintf(stamp, sizeof(stamp), "%04d-%02d-%02d_%02d%02d%02d",
		st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
	{
		const char *tmpl = g_cfg.log_name[0] ? g_cfg.log_name : "%_wiper_log.txt";
		const char *pct = strchr(tmpl, '%');
		if (pct) {
			size_t pre = (size_t)(pct - tmpl);
			_snprintf(name, sizeof(name), "%.*s%s%s", (int)pre, tmpl, stamp, pct + 1);
		} else
			_snprintf(name, sizeof(name), "%s_%s", stamp, tmpl);
	}
	u8_to_wide(name, wname, 128);
	path_join(out, n, g_cfg.local_path, wname);
}

/* Run one zd-win invocation; returns process exit code (or -1). Abort => -2 */
static int run_zd(HWND hwnd, FILE *log, wchar_t *cmd) {
	STARTUPINFOW si;
	PROCESS_INFORMATION pi;
	SECURITY_ATTRIBUTES sa;
	HANDLE rd = NULL, wr = NULL;
	char buf[512], carry[1024];
	int carry_len = 0;
	DWORD n, code = 1;

	memset(&sa, 0, sizeof(sa));
	sa.nLength = sizeof(sa);
	sa.bInheritHandle = TRUE;
	if (!CreatePipe(&rd, &wr, &sa, 0)) return -1;
	SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
	memset(&si, 0, sizeof(si));
	si.cb = sizeof(si);
	si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
	si.wShowWindow = SW_HIDE;
	si.hStdOutput = wr;
	si.hStdError = wr;
	memset(&pi, 0, sizeof(pi));
	if (!CreateProcessW(NULL, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
		CloseHandle(rd); CloseHandle(wr);
		return -1;
	}
	CloseHandle(wr);

	while (ReadFile(rd, buf, sizeof(buf), &n, NULL) && n > 0) {
		DWORD i;
		if (InterlockedCompareExchange(&g_abort, 0, 0)) {
			TerminateProcess(pi.hProcess, 1);
			code = (DWORD)-2;
			break;
		}
		for (i = 0; i < n; i++) {
			char c = buf[i];
			if (c == '\r' || c == '\n') {
				if (c == '\r' && i + 1 < n && buf[i + 1] == '\n') i++;
				if (carry_len > 0) {
					char *s = carry;
					int replace;
					carry[carry_len] = 0;
					while (*s == ' ' || *s == '\t') s++;
					if (*s) {
						replace = (s[0] == '.' && s[1] == '.' && s[2] == '.');
						ui_echo_u8(hwnd, s, replace);
						if (!replace) log_write(log, s);
					}
					carry_len = 0;
				}
			} else if (carry_len < (int)sizeof(carry) - 1) {
				carry[carry_len++] = c;
			}
		}
	}
	if (carry_len > 0 && code != (DWORD)-2) {
		char *s = carry;
		carry[carry_len] = 0;
		while (*s == ' ' || *s == '\t') s++;
		if (*s) {
			int replace = (s[0] == '.' && s[1] == '.' && s[2] == '.');
			ui_echo_u8(hwnd, s, replace);
			if (!replace) log_write(log, s);
		}
	}
	WaitForSingleObject(pi.hProcess, INFINITE);
	if (code != (DWORD)-2)
		GetExitCodeProcess(pi.hProcess, &code);
	CloseHandle(pi.hProcess);
	CloseHandle(pi.hThread);
	CloseHandle(rd);
	if (InterlockedCompareExchange(&g_abort, 0, 0)) return -2;
	return (int)code;
}

static void build_zd_cmd(wchar_t *cmd, int n, char mode, const WorkerArg *wa, int bs, int g_blocks) {
	wchar_t opt[128];
	_snwprintf(cmd, n, L"\"%s\"", g_cfg.zd_path);
	if (mode == 'a') wcscat(cmd, L" -a");
	else if (mode == 'x') wcscat(cmd, L" -x");
	else if (mode == 'f') wcscat(cmd, L" -f");
	else if (mode == 'v') wcscat(cmd, L" -v");
	else if (mode == 'g') {
		_snwprintf(opt, 128, L" -g %d", g_blocks);
		wcscat(cmd, opt);
	} 	/* 's' = selective 0x00 (default zd mode, no mode flag) */
	if (mode == 's' || mode == 'a' || mode == 'x' || mode == 'f' || mode == 'v' || mode == 'g') {
		_snwprintf(opt, 128, L" -b %d", bs);
		wcscat(cmd, opt);
	}
	if (wa->offset) {
		_snwprintf(opt, 128, L" -o %lld", (long long)wa->offset);
		wcscat(cmd, opt);
	}
	if (wa->omit) {
		_snwprintf(opt, 128, L" -e %lld", (long long)wa->omit);
		wcscat(cmd, opt);
	}
	_snwprintf(opt, 128, L" -m %d -r %d", wa->max_errors, wa->max_retries);
	wcscat(cmd, opt);
	wcscat(cmd, L" \"");
	wcscat(cmd, wa->target_id);
	wcscat(cmd, L"\"");
}

static int run_diskpart(HWND hwnd, FILE *log, WorkerArg *wa) {
	wchar_t script[MAX_PATH_U], letter[8] = L"", cmd[512];
	char u8script[MAX_PATH_U], body[1024];
	FILE *sf;
	int disk = physical_num_from_id(wa->target_id);
	int do_format = (wa->fs[0] && strcmp(wa->fs, "none") != 0);
	STARTUPINFOW si;
	PROCESS_INFORMATION pi;
	DWORD code = 1;
	int attempt;

	if (disk < 0) return -1;
	ui_echo_u8(hwnd, g_lab.running_diskpart, 0);
	log_write(log, g_lab.running_diskpart);

	if (do_format)
		pick_volume_letter(wa, letter, 8);

	_snwprintf(script, MAX_PATH_U, L"%s\\diskpart_%u.txt", g_cfg.local_path, (unsigned)GetCurrentProcessId());
	{
		char *p = body;
		int left = (int)sizeof(body);
		int k = _snprintf(p, left, "select disk %d\nclean\nconvert %s\n", disk, wa->create);
		p += k; left -= k;
		if (do_format && left > 0) {
			k = _snprintf(p, left, "create partition primary\nformat quick fs=%s label=%s\n",
				wa->fs, wa->label[0] ? wa->label : "Volume");
			p += k; left -= k;
			if (letter[0] && left > 0)
				_snprintf(p, left, "assign letter=%c\n", (char)letter[0]);
		}
	}
	WideCharToMultiByte(CP_ACP, 0, script, -1, u8script, MAX_PATH_U, NULL, NULL);
	sf = _wfopen(script, L"w");
	if (!sf) return -1;
	fputs(body, sf);
	fclose(sf);

	_snwprintf(cmd, 512, L"diskpart /s \"%s\"", script);
	memset(&si, 0, sizeof(si));
	si.cb = sizeof(si);
	si.dwFlags = STARTF_USESHOWWINDOW;
	si.wShowWindow = SW_HIDE;
	memset(&pi, 0, sizeof(pi));
	if (!CreateProcessW(NULL, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
		DeleteFileW(script);
		return -1;
	}
	WaitForSingleObject(pi.hProcess, INFINITE);
	GetExitCodeProcess(pi.hProcess, &code);
	CloseHandle(pi.hProcess);
	CloseHandle(pi.hThread);
	DeleteFileW(script);
	if (code != 0) return (int)code;
	if (!do_format || !letter[0]) return 0;

	for (attempt = 0; attempt < g_cfg.assign_attempts; attempt++) {
		wchar_t root[8];
		_snwprintf(root, 8, L"%c:\\", letter[0]);
		if (GetFileAttributesW(root) != INVALID_FILE_ATTRIBUTES) {
			wcsncpy(wa->assigned, letter, 7);
			wa->assigned[7] = 0;
			return 0;
		}
		Sleep(1000);
		if (InterlockedCompareExchange(&g_abort, 0, 0)) return -2;
	}
	{
		char msg[160];
		char *pct = strstr(g_lab.assign_error, "%");
		if (pct) {
			size_t pre = (size_t)(pct - g_lab.assign_error);
			char let[8];
			WideCharToMultiByte(CP_UTF8, 0, letter, -1, let, 8, NULL, NULL);
			_snprintf(msg, sizeof(msg), "%.*s%s%s", (int)pre, g_lab.assign_error, let, pct + 1);
		} else
			copy_str(msg, sizeof(msg), g_lab.assign_error);
		ui_echo_u8(hwnd, msg, 0);
		log_write(log, msg);
	}
	return -1;
}

static DWORD WINAPI worker_proc(LPVOID arg) {
	WorkerArg *wa = (WorkerArg *)arg;
	FILE *log = NULL;
	wchar_t cmd[1024];
	char head[1024], app[128];
	int rc = 0;
	size_t tlen;
	char first, last;

	make_log_path(wa->log_path, MAX_PATH_U);
	log = _wfopen(wa->log_path, L"w");
	{
		const char *hl = wa->head_line[0] ? wa->head_line : g_lab.default_head_line;
		_snprintf(app, sizeof(app), "Wiper v%s", VERSION);
		{
			char *pct = strstr(g_lab.log_head, "%");
			if (pct) {
				size_t pre = (size_t)(pct - g_lab.log_head);
				_snprintf(head, sizeof(head), "%s\n\n%.*s%s%s\n", hl, (int)pre, g_lab.log_head, app, pct + 1);
			} else
				_snprintf(head, sizeof(head), "%s\n\n%s\n", hl, g_lab.log_head);
		}
		log_write(log, head);
	}

	tlen = strlen(wa->task);
	first = wa->task[0];
	last = tlen > 0 ? wa->task[tlen - 1] : 0;

	if (first == 's' || first == 'a' || first == 'x' || first == 'f') {
		if (last == 'v' || last == 'g')
			ui_echo_u8(wa->hwnd, g_lab.additional_verify, 0);
		build_zd_cmd(cmd, 1024, first, wa, wa->wipe_bs, wa->g_blocks);
		{
			char msg[1100], u8cmd[1100];
			WideCharToMultiByte(CP_UTF8, 0, cmd, -1, u8cmd, sizeof(u8cmd), NULL, NULL);
			{
				char *pct = strstr(g_lab.executing, "%");
				if (pct) {
					size_t pre = (size_t)(pct - g_lab.executing);
					_snprintf(msg, sizeof(msg), "%.*s%s%s", (int)pre, g_lab.executing, u8cmd, pct + 1);
				} else
					_snprintf(msg, sizeof(msg), "%s %s", g_lab.executing, u8cmd);
			}
			ui_echo_u8(wa->hwnd, msg, 0);
			log_write(log, msg);
		}
		rc = run_zd(wa->hwnd, log, cmd);
		if (rc == -2) goto done;
		if (rc != 0) goto done;
	}

	if (last == 'v' || last == 'g') {
		char mode = last;
		ui_echo_u8(wa->hwnd, g_lab.verification, 0);
		log_write(log, g_lab.verification);
		build_zd_cmd(cmd, 1024, mode, wa, wa->verify_bs, wa->g_blocks);
		{
			char msg[1100], u8cmd[1100];
			WideCharToMultiByte(CP_UTF8, 0, cmd, -1, u8cmd, sizeof(u8cmd), NULL, NULL);
			{
				char *pct = strstr(g_lab.executing, "%");
				if (pct) {
					size_t pre = (size_t)(pct - g_lab.executing);
					_snprintf(msg, sizeof(msg), "%.*s%s%s", (int)pre, g_lab.executing, u8cmd, pct + 1);
				} else
					_snprintf(msg, sizeof(msg), "%s %s", g_lab.executing, u8cmd);
			}
			ui_echo_u8(wa->hwnd, msg, 0);
			log_write(log, msg);
		}
		rc = run_zd(wa->hwnd, log, cmd);
		if (rc == -2) goto done;
		if (rc != 0) goto done;
		ui_echo_u8(wa->hwnd, g_lab.verification_passed, 0);
		log_write(log, g_lab.verification_passed);
	}

	if ((first == 'v' || first == 'g') && tlen == 1)
		goto finish_ok;
	if (strcmp(wa->create, "none") == 0)
		goto finish_ok;

	rc = run_diskpart(wa->hwnd, log, wa);
	if (rc == -2) goto done;
	if (rc != 0) goto done;

finish_ok:
	log_write(log, g_lab.finished);
	ui_echo_u8(wa->hwnd, g_lab.finished, 0);
	rc = 0;
done:
	if (rc == -2) {
		log_write(log, g_lab.aborted);
		ui_echo_u8(wa->hwnd, g_lab.aborted_by_user, 0);
	} else if (rc != 0)
		log_write(log, g_lab.aborted);
	if (log) fclose(log);
	if (rc == 0 && wa->assigned[0]) {
		wchar_t dest[MAX_PATH_U], *slash = wcsrchr(wa->log_path, L'\\');
		const wchar_t *base = slash ? slash + 1 : wa->log_path;
		_snwprintf(dest, MAX_PATH_U, L"%c:\\%s", wa->assigned[0], base);
		if (!CopyFileW(wa->log_path, dest, FALSE)) {
			wchar_t msg[256];
			_snwprintf(msg, 256, L"Could not copy log to %s", dest);
			ui_echo(wa->hwnd, msg, 0);
		} else {
			wchar_t msg[256];
			_snwprintf(msg, 256, L"Log written to %s", dest);
			ui_echo(wa->hwnd, msg, 0);
		}
	}
	PostMessageW(wa->hwnd, WM_APP + 2, (WPARAM)(rc == -2 ? WIPER_ABORT_CODE : (DWORD)rc), 0);
	free(wa);
	return 0;
}

static void start_wipe(HWND hwnd) {
	WorkerArg *wa;
	wchar_t warn[512];
	char u8warn[512];
	int i;

	if (g_busy) return;
	read_fields(hwnd);
	if (!g_set.target_id[0]) return;

	i = ListView_GetNextItem(GetDlgItem(hwnd, IDC_DRIVE_LIST), -1, LVNI_SELECTED);
	if (i >= 0 && (!g_drives[i].is_physical || g_drives[i].forbidden)) {
		wchar_t e[128];
		u8_to_wide(g_lab.error, e, 128);
		MessageBoxW(hwnd, L"Select a non-system physical drive", e, MB_ICONERROR);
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

	SetDlgItemTextW(hwnd, IDC_INFO, L"");

	wa = (WorkerArg *)calloc(1, sizeof(WorkerArg));
	wa->hwnd = hwnd;
	wcsncpy(wa->target_id, g_set.target_id, 63);
	copy_str(wa->task, sizeof(wa->task), g_set.task);
	copy_str(wa->create, sizeof(wa->create), g_set.create);
	copy_str(wa->fs, sizeof(wa->fs), g_set.fs);
	copy_str(wa->label, sizeof(wa->label), g_set.label);
	copy_str(wa->head_line, sizeof(wa->head_line), g_set.head_line);
	wa->wipe_bs = g_set.wipe_bs ? g_set.wipe_bs :
		((g_set.task[0] == 's' || g_set.task[0] == 'f') ? g_set.wipe_ssd_bs : g_set.wipe_hdd_bs);
	wa->verify_bs = g_set.verify_bs;
	wa->g_blocks = g_set.g_blocks;
	wa->max_errors = g_set.max_errors;
	wa->max_retries = g_set.max_retries;
	wa->offset = g_set.offset;
	wa->omit = g_set.omit;
	collect_old_letters(wa);

	InterlockedExchange(&g_abort, 0);
	g_busy = 1;
	{ wchar_t a[64]; u8_to_wide(g_lab.abort, a, 64); SetDlgItemTextW(hwnd, IDC_QUIT, a); }
	EnableWindow(GetDlgItem(hwnd, IDC_START), FALSE);
	g_worker = CreateThread(NULL, 0, worker_proc, wa, 0, NULL);
}

static void apply_ui_font(HWND hwnd) {
	if (g_ui_font && hwnd)
		SendMessageW(hwnd, WM_SETFONT, (WPARAM)g_ui_font, TRUE);
}

static HWND add_label(HWND parent, const char *text, int x, int y, int w, int h) {
	wchar_t wt[256];
	HWND hw;
	u8_to_wide(text, wt, 256);
	/* Owner-draw: left-aligned, vertically centered on the row midline */
	hw = CreateWindowW(L"STATIC", wt, WS_CHILD | WS_VISIBLE | SS_OWNERDRAW | SS_NOTIFY,
		x, y, w, h, parent, NULL, g_inst, NULL);
	apply_ui_font(hw);
	return hw;
}

/* Entry fields only: eat Enter so ES_MULTILINE stays one visual line (needed for EM_SETRECT) */
static LRESULT CALLBACK entry_edit_proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
	WNDPROC prev = (WNDPROC)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
	if (msg == WM_CHAR && (wParam == '\r' || wParam == '\n'))
		return 0;
	if (msg == WM_KEYDOWN && (wParam == VK_RETURN || wParam == VK_ESCAPE))
		return 0;
	if (msg == WM_GETDLGCODE)
		return (prev ? CallWindowProcW(prev, hwnd, msg, wParam, lParam) : 0) | DLGC_WANTCHARS;
	return prev ? CallWindowProcW(prev, hwnd, msg, wParam, lParam)
		: DefWindowProcW(hwnd, msg, wParam, lParam);
}

static HWND add_edit(HWND parent, int id, int x, int y, int w, int h) {
	HWND hw;
	WNDPROC prev;
	/*
	 * ES_MULTILINE is required: EM_SETRECT is ignored on single-line edits
	 * (that is why text stayed top-aligned). Still looks like one line.
	 */
	hw = CreateWindowExW(0, L"EDIT", L"",
		WS_CHILD | WS_VISIBLE | WS_BORDER | ES_MULTILINE | ES_AUTOHSCROLL,
		x, y, w, h, parent, (HMENU)(INT_PTR)id, g_inst, NULL);
	apply_ui_font(hw);
	prev = (WNDPROC)SetWindowLongPtrW(hw, GWLP_WNDPROC, (LONG_PTR)entry_edit_proc);
	SetWindowLongPtrW(hw, GWLP_USERDATA, (LONG_PTR)prev);
	return hw;
}

static HWND add_combo(HWND parent, int id, int x, int y, int w, int h) {
	HWND hw = CreateWindowW(L"COMBOBOX", L"",
		WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | WS_VSCROLL,
		x, y, w, h, parent, (HMENU)(INT_PTR)id, g_inst, NULL);
	apply_ui_font(hw);
	return hw;
}

static HWND add_button(HWND parent, int id, const char *text, int x, int y, int w, int h) {
	wchar_t wt[256];
	HWND hw;
	u8_to_wide(text, wt, 256);
	hw = CreateWindowW(L"BUTTON", wt, WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON | BS_VCENTER,
		x, y, w, h, parent, (HMENU)(INT_PTR)id, g_inst, NULL);
	apply_ui_font(hw);
	return hw;
}

/* Vertically center entry text (EM_SETRECT only works with ES_MULTILINE) */
static void vcenter_edit(HWND ed) {
	RECT rc, fmt;
	TEXTMETRICW tm;
	HDC hdc;
	HFONT font, old = NULL;
	int top, th;
	if (!ed || !IsWindow(ed)) return;
	/* Skip the multiline log pane */
	if ((GetWindowLongW(ed, GWL_STYLE) & (ES_MULTILINE | ES_READONLY | WS_VSCROLL))
			== (ES_MULTILINE | ES_READONLY | WS_VSCROLL))
		return;
	GetClientRect(ed, &rc);
	if (rc.right <= 0 || rc.bottom <= 0) return;
	hdc = GetDC(ed);
	font = g_ui_font ? g_ui_font : (HFONT)SendMessageW(ed, WM_GETFONT, 0, 0);
	if (!font) font = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
	old = (HFONT)SelectObject(hdc, font);
	GetTextMetricsW(hdc, &tm);
	SelectObject(hdc, old);
	ReleaseDC(ed, hdc);
	th = tm.tmHeight;
	top = rc.top + (rc.bottom - rc.top - th) / 2;
	if (top < rc.top) top = rc.top;
	fmt.left = rc.left + 4;
	fmt.right = rc.right - 2;
	if (fmt.right < fmt.left + 8) fmt.right = rc.right;
	fmt.top = top;
	fmt.bottom = rc.bottom;
	SendMessageW(ed, EM_SETRECT, 0, (LPARAM)&fmt);
	InvalidateRect(ed, NULL, TRUE);
}

/* Place label + edit on the same row midline (identical y/height) */
static void place_labeled_edit(HWND lbl, HWND ed, int col_x, int y, int row_h,
		int col_w, int lbl_w, int edit_w) {
	SetWindowPos(lbl, NULL, col_x, y, lbl_w, row_h, SWP_NOZORDER);
	SetWindowPos(ed, NULL, col_x + col_w - edit_w, y, edit_w, row_h, SWP_NOZORDER);
	vcenter_edit(ed);
	InvalidateRect(lbl, NULL, TRUE);
}

/* Rewrite default_lang in the portable config.toml next to the exe */
static int save_default_lang(const char *lang) {
	wchar_t path[MAX_PATH_U], tmp_path[MAX_PATH_U];
	FILE *in, *out;
	char line[1024];
	int replaced = 0;

	if (!lang || !lang[0]) return -1;
	path_join(path, MAX_PATH_U, g_cfg.app_dir, L"config.toml");
	path_join(tmp_path, MAX_PATH_U, g_cfg.app_dir, L"config.toml.tmp");
	in = _wfopen(path, L"r");
	if (!in) return -1;
	out = _wfopen(tmp_path, L"w");
	if (!out) { fclose(in); return -1; }

	while (fgets(line, sizeof(line), in)) {
		char *p = line;
		while (*p == ' ' || *p == '\t') p++;
		if (strncmp(p, "default_lang", 12) == 0) {
			char sep = p[12];
			if (sep == ' ' || sep == '\t' || sep == '=') {
				fprintf(out, "default_lang = \"%s\"\n", lang);
				replaced = 1;
				continue;
			}
		}
		fputs(line, out);
	}
	fclose(in);
	fclose(out);
	if (!replaced) {
		DeleteFileW(tmp_path);
		return -1;
	}
	if (!MoveFileExW(tmp_path, path, MOVEFILE_REPLACE_EXISTING)) {
		DeleteFileW(tmp_path);
		return -1;
	}
	copy_str(g_cfg.default_lang, sizeof(g_cfg.default_lang), lang);
	copy_str(g_set.lang, sizeof(g_set.lang), lang);
	return 0;
}

static void restart_app(HWND hwnd) {
	wchar_t exe[MAX_PATH_U];
	STARTUPINFOW si;
	PROCESS_INFORMATION pi;

	GetModuleFileNameW(NULL, exe, MAX_PATH_U);
	memset(&si, 0, sizeof(si));
	si.cb = sizeof(si);
	memset(&pi, 0, sizeof(pi));
	if (CreateProcessW(exe, NULL, NULL, NULL, FALSE, 0, NULL, g_cfg.app_dir, &si, &pi)) {
		CloseHandle(pi.hProcess);
		CloseHandle(pi.hThread);
		DestroyWindow(hwnd);
	} else {
		MessageBoxW(hwnd, L"Could not restart Wiper.", L"Wiper", MB_ICONERROR);
	}
}

static void layout_controls(HWND hwnd) {
	RECT rc;
	int pad = g_pad, y, row_h = ROW_H, edit_w, col_w, x0, x1, gap;
	int info_h, start_w = 220, lbl_w, field_gap = 6;
	HWND lv;
	GetClientRect(hwnd, &rc);
	gap = pad / 2;
	if (gap < 4) gap = 4;
	/* Two equal columns; all entry fields share one width, maximized to fit */
	col_w = (rc.right - 3 * pad) / 2;
	if (col_w < 200) col_w = 200;
	x0 = pad;
	x1 = pad * 2 + col_w;
	lbl_w = LBL_MIN_W;
	edit_w = col_w - lbl_w - field_gap;
	if (edit_w < EDIT_MIN_W) {
		edit_w = EDIT_MIN_W;
		lbl_w = col_w - edit_w - field_gap;
		if (lbl_w < 60) lbl_w = 60;
	}

	lv = GetDlgItem(hwnd, IDC_DRIVE_LIST);
	SetWindowPos(lv, NULL, pad, pad, rc.right - 2 * pad, DRIVE_LIST_H, SWP_NOZORDER);
	resize_drive_columns(lv);
	y = pad + DRIVE_LIST_H + pad;

	SetWindowPos(GetDlgItem(hwnd, IDC_TASK), NULL, x0, y, rc.right - 2 * pad, 200, SWP_NOZORDER);
	y += row_h + gap;

	place_labeled_edit(g_lbl[LBL_WIPE_BS], GetDlgItem(hwnd, IDC_WIPE_BS),
		x0, y, row_h, col_w, lbl_w, edit_w);
	place_labeled_edit(g_lbl[LBL_VERIFY_BS], GetDlgItem(hwnd, IDC_VERIFY_BS),
		x1, y, row_h, col_w, lbl_w, edit_w);
	y += row_h + gap;

	place_labeled_edit(g_lbl[LBL_OFFSET], GetDlgItem(hwnd, IDC_OFFSET),
		x0, y, row_h, col_w, lbl_w, edit_w);
	place_labeled_edit(g_lbl[LBL_OMIT], GetDlgItem(hwnd, IDC_OMIT),
		x1, y, row_h, col_w, lbl_w, edit_w);
	y += row_h + gap;

	place_labeled_edit(g_lbl[LBL_G_BLOCKS], GetDlgItem(hwnd, IDC_G_BLOCKS),
		x0, y, row_h, col_w, lbl_w, edit_w);
	place_labeled_edit(g_lbl[LBL_MAX_ERR], GetDlgItem(hwnd, IDC_MAX_ERRORS),
		x1, y, row_h, col_w, lbl_w, edit_w);
	y += row_h + gap;

	place_labeled_edit(g_lbl[LBL_MAX_RET], GetDlgItem(hwnd, IDC_MAX_RETRIES),
		x0, y, row_h, col_w, lbl_w, edit_w);
	place_labeled_edit(g_lbl[LBL_LABEL], GetDlgItem(hwnd, IDC_LABEL),
		x1, y, row_h, col_w, lbl_w, edit_w);
	y += row_h + gap;

	SetWindowPos(GetDlgItem(hwnd, IDC_CREATE), NULL, x0, y, col_w, 200, SWP_NOZORDER);
	SetWindowPos(GetDlgItem(hwnd, IDC_FS), NULL, x1, y, col_w, 200, SWP_NOZORDER);
	y += row_h + gap;

	/* Headline: same row midline for label + entry */
	SetWindowPos(g_lbl[LBL_HEAD], NULL, x0, y, 90, row_h, SWP_NOZORDER);
	SetWindowPos(GetDlgItem(hwnd, IDC_HEADLINE), NULL, x0 + 90, y,
		rc.right - x0 - 90 - pad, row_h, SWP_NOZORDER);
	vcenter_edit(GetDlgItem(hwnd, IDC_HEADLINE));
	InvalidateRect(g_lbl[LBL_HEAD], NULL, TRUE);
	y += row_h + gap;

	SetWindowPos(GetDlgItem(hwnd, IDC_START), NULL, rc.right - pad - start_w, y, start_w, row_h + 2, SWP_NOZORDER);
	y += row_h + pad;

	info_h = rc.bottom - y - row_h - 2 * pad;
	if (info_h < INFO_MIN_H) info_h = INFO_MIN_H;
	SetWindowPos(GetDlgItem(hwnd, IDC_INFO), NULL, pad, y, rc.right - 2 * pad, info_h, SWP_NOZORDER);
	y = rc.bottom - row_h - pad;
	{
		int quit_w = 110, quit_x = rc.right - pad - quit_w;
		int shut_w;
		SetWindowPos(g_lbl[LBL_LANG], NULL, x0, y, 70, row_h, SWP_NOZORDER);
		SetWindowPos(GetDlgItem(hwnd, IDC_LANG), NULL, x0 + 70, y, 110, 200, SWP_NOZORDER);
		/* Keep shutdown from covering Quit (overlap made Quit vanish on hover) */
		shut_w = quit_x - pad - x1;
		if (shut_w > col_w) shut_w = col_w;
		if (shut_w < 80) shut_w = 80;
		SetWindowPos(GetDlgItem(hwnd, IDC_QUIT), NULL, quit_x, y, quit_w, row_h, SWP_NOZORDER);
		SetWindowPos(GetDlgItem(hwnd, IDC_SHUTDOWN), NULL, x1, y, shut_w, row_h, SWP_NOZORDER);
		InvalidateRect(g_lbl[LBL_LANG], NULL, TRUE);
	}
}

static void create_controls(HWND hwnd) {
	HWND lv;
	LVCOLUMNW col;
	INITCOMMONCONTROLSEX icc;
	icc.dwSize = sizeof(icc);
	icc.dwICC = ICC_LISTVIEW_CLASSES;
	InitCommonControlsEx(&icc);

	if (!g_ui_font)
		g_ui_font = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
	apply_ui_font(hwnd);

	lv = CreateWindowExW(0, WC_LISTVIEWW, L"",
		WS_CHILD | WS_VISIBLE | WS_BORDER | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER,
		0, 0, 100, 100, hwnd, (HMENU)IDC_DRIVE_LIST, g_inst, NULL);
	apply_ui_font(lv);
	ListView_SetExtendedListViewStyle(lv, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
	memset(&col, 0, sizeof(col));
	col.mask = LVCF_TEXT | LVCF_WIDTH;
	col.pszText = L"Device"; col.cx = DRIVE_COL_ID_W; ListView_InsertColumn(lv, 0, &col);
	col.pszText = L"Info"; col.cx = 240; ListView_InsertColumn(lv, 1, &col);
	col.pszText = L"Size"; col.cx = DRIVE_COL_SIZE_W; ListView_InsertColumn(lv, 2, &col);

	g_lbl[LBL_WIPE_BS] = add_label(hwnd, g_lab.wipe_blocksize, 0, 0, 80, 24);
	g_lbl[LBL_VERIFY_BS] = add_label(hwnd, g_lab.verify_blocksize, 0, 0, 80, 24);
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
	{
		HWND info = CreateWindowExW(0, L"EDIT", L"",
			WS_CHILD | WS_VISIBLE | WS_BORDER | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY,
			0, 0, 100, 100, hwnd, (HMENU)IDC_INFO, g_inst, NULL);
		apply_ui_font(info);
	}
	add_combo(hwnd, IDC_LANG, 0, 0, 100, 200);
	{
		wchar_t wt[128];
		HWND sh;
		u8_to_wide(g_lab.shutdown, wt, 128);
		sh = CreateWindowW(L"BUTTON", wt, WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX | BS_VCENTER,
			0, 0, 160, 24, hwnd, (HMENU)IDC_SHUTDOWN, g_inst, NULL);
		apply_ui_font(sh);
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
	case WM_GETMINMAXINFO: {
		MINMAXINFO *mmi = (MINMAXINFO *)lParam;
		RECT wr = { 0, 0, MIN_CLIENT_W, MIN_CLIENT_H };
		AdjustWindowRectEx(&wr, WS_OVERLAPPEDWINDOW, FALSE, 0);
		mmi->ptMinTrackSize.x = wr.right - wr.left;
		mmi->ptMinTrackSize.y = wr.bottom - wr.top;
		return 0;
	}
	case WM_SIZE:
		layout_controls(hwnd);
		return 0;
	case WM_CTLCOLORSTATIC:
	case WM_CTLCOLOREDIT: {
		/* Labels + edit/combo fields: same white window background (no grey) */
		HDC hdc = (HDC)wParam;
		SetTextColor(hdc, GetSysColor(COLOR_WINDOWTEXT));
		SetBkColor(hdc, GetSysColor(COLOR_WINDOW));
		SetBkMode(hdc, OPAQUE);
		return (LRESULT)GetSysColorBrush(COLOR_WINDOW);
	}
	case WM_DRAWITEM: {
		DRAWITEMSTRUCT *dis = (DRAWITEMSTRUCT *)lParam;
		if (dis && dis->CtlType == ODT_STATIC) {
			wchar_t text[256];
			HFONT old = NULL;
			GetWindowTextW(dis->hwndItem, text, 256);
			FillRect(dis->hDC, &dis->rcItem, GetSysColorBrush(COLOR_WINDOW));
			if (g_ui_font) old = (HFONT)SelectObject(dis->hDC, g_ui_font);
			SetBkMode(dis->hDC, TRANSPARENT);
			SetTextColor(dis->hDC, GetSysColor(COLOR_WINDOWTEXT));
			/* DT_VCENTER: same midline as vcenter_edit() on the paired entry */
			DrawTextW(dis->hDC, text, -1, &dis->rcItem,
				DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
			if (old) SelectObject(dis->hDC, old);
			return TRUE;
		}
		break;
	}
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
				/* Refresh start button text for current selection */
				{
					int sel = ListView_GetNextItem(GetDlgItem(hwnd, IDC_DRIVE_LIST), -1, LVNI_SELECTED);
					if (sel >= 0) apply_drive_selection(hwnd, sel);
				}
			}
			break;
		case IDC_LANG:
			if (HIWORD(wParam) == CBN_SELCHANGE) {
				int i = (int)SendDlgItemMessageW(hwnd, IDC_LANG, CB_GETCURSEL, 0, 0);
				if (i >= 0 && i < g_cfg.nlang) {
					if (g_busy) {
						MessageBoxW(hwnd, L"Cannot change language while a wipe is running.", L"Wiper", MB_ICONWARNING);
						break;
					}
					if (strcmp(g_cfg.lang_names[i], g_cfg.default_lang) == 0)
						break;
					if (save_default_lang(g_cfg.lang_names[i]) != 0) {
						MessageBoxW(hwnd, L"Could not update config.toml", L"Wiper", MB_ICONERROR);
						break;
					}
					restart_app(hwnd);
				}
			}
			break;
		}
		return 0;
	case WM_NOTIFY: {
		NMHDR *nm = (NMHDR *)lParam;
		if (nm->idFrom != IDC_DRIVE_LIST)
			return 0;
		if (nm->code == NM_CUSTOMDRAW) {
			NMLVCUSTOMDRAW *cd = (NMLVCUSTOMDRAW *)lParam;
			if (cd->nmcd.dwDrawStage == CDDS_PREPAINT)
				return CDRF_NOTIFYITEMDRAW;
			if (cd->nmcd.dwDrawStage == CDDS_ITEMPREPAINT) {
				int row = (int)cd->nmcd.dwItemSpec;
				/* Gray non-selectable rows (volumes / system disks); keep system selection colors when highlighted */
				if (row >= 0 && row < g_ndrives && g_drives[row].forbidden
						&& !(cd->nmcd.uItemState & CDIS_SELECTED)) {
					cd->clrText = CLR_DISABLED_FG;
					cd->clrTextBk = GetSysColor(COLOR_WINDOW);
				}
				return CDRF_DODEFAULT;
			}
			return CDRF_DODEFAULT;
		}
		if (nm->code == LVN_ITEMCHANGED) {
			NMLISTVIEW *nmlv = (NMLISTVIEW *)lParam;
			if ((nmlv->uNewState & LVIS_SELECTED) && nmlv->iItem >= 0 && nmlv->iItem < g_ndrives) {
				int row = nmlv->iItem;
				/* Volumes: move highlight to parent physical and keep it marked */
				if (!g_drives[row].is_physical) {
					int parent = g_drives[row].parent_row;
					if (parent >= 0 && parent < g_ndrives)
						select_drive_row(hwnd, parent);
					else
						apply_drive_selection(hwnd, -1);
					return 0;
				}
				apply_drive_selection(hwnd, row);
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
		if (code == WIPER_ABORT_CODE || InterlockedCompareExchange(&g_abort, 0, 0)) {
			u8_to_wide(g_lab.info, t, 64);
			u8_to_wide(g_lab.aborted_by_user, m, 128);
			MessageBoxW(hwnd, m, t, MB_OK | MB_ICONINFORMATION);
		} else if (code == 0) {
			if (IsDlgButtonChecked(hwnd, IDC_SHUTDOWN) == BST_CHECKED)
				ShellExecuteW(NULL, L"open", L"shutdown", L"/s /t 60", NULL, SW_HIDE);
			refresh_drives(hwnd);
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

	{
		WNDCLASSEXW wcx;
		HICON icon = LoadIconW(hi, MAKEINTRESOURCEW(IDI_APPICON));
		if (!icon) icon = LoadIcon(NULL, IDI_APPLICATION);
		memset(&wcx, 0, sizeof(wcx));
		wcx.cbSize = sizeof(wcx);
		wcx.lpfnWndProc = WndProc;
		wcx.hInstance = hi;
		wcx.hCursor = LoadCursor(NULL, IDC_ARROW);
		wcx.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
		wcx.lpszClassName = L"WiperMainWnd";
		wcx.hIcon = icon;
		wcx.hIconSm = icon;
		RegisterClassExW(&wcx);

		_snwprintf(title, 128, L"Wiper v%S", VERSION);
		{
			int cw = (int)(MIN_CLIENT_W * GUI.min_width_factor);
			int ch = MIN_CLIENT_H + (int)(INFO_MIN_H * GUI.min_height_factor);
			RECT wr = { 0, 0, cw, ch };
			if (cw < MIN_CLIENT_W) cw = MIN_CLIENT_W;
			wr.right = cw;
			wr.bottom = ch;
			AdjustWindowRectEx(&wr, WS_OVERLAPPEDWINDOW, FALSE, 0);
			g_hwnd = CreateWindowExW(0, L"WiperMainWnd", title,
				WS_OVERLAPPEDWINDOW | WS_VISIBLE,
				CW_USEDEFAULT, CW_USEDEFAULT,
				wr.right - wr.left, wr.bottom - wr.top,
				NULL, NULL, hi, NULL);
		}
		SendMessageW(g_hwnd, WM_SETICON, ICON_BIG, (LPARAM)icon);
		SendMessageW(g_hwnd, WM_SETICON, ICON_SMALL, (LPARAM)icon);
	}
	ShowWindow(g_hwnd, show);
	UpdateWindow(g_hwnd);

	while (GetMessageW(&msg, NULL, 0, 0) > 0) {
		TranslateMessage(&msg);
		DispatchMessageW(&msg);
	}
	return (int)msg.wParam;
}
