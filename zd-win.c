/* zd-win */
/* Written for Windows + MinGW-W64 */
/* Author: Markus Thilo */
/* E-mail: markus.thilo@gmail.com */
/* License: GPL-3 */

/* Version */
const char *VERSION = "2.0.0_2026-11-28";

#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <malloc.h>
#include <unistd.h>
#include <time.h>
#include <windows.h>
#include <winioctl.h>
#include <ntddscsi.h>

#define MAX_WORKERS 64
#define WORK_WIPE_ALL   0
#define WORK_SELECTIVE  1
#define WORK_VERIFY     2

/* MinGW may lack STORAGE_REINITIALIZE_MEDIA / sanitize enums */
#ifndef StorageSanitizeMethodDefault
typedef enum _STORAGE_SANITIZE_METHOD {
	StorageSanitizeMethodDefault = 0,
	StorageSanitizeMethodBlockErase = 1,
	StorageSanitizeMethodCryptoErase = 2
} STORAGE_SANITIZE_METHOD;
#endif

#ifndef _STORAGE_REINITIALIZE_MEDIA_
#define _STORAGE_REINITIALIZE_MEDIA_
typedef struct _STORAGE_REINITIALIZE_MEDIA {
	ULONG Version;
	ULONG Size;
	ULONG TimeoutInSeconds;
	struct {
		ULONG SanitizeMethod : 4;
		ULONG DisallowUnrestrictedSanitizeExit : 1;
		ULONG Reserved : 27;
	} SanitizeOption;
} STORAGE_REINITIALIZE_MEDIA, *PSTORAGE_REINITIALIZE_MEDIA;
#endif

/* ATA security / identify */
#define ATA_CMD_IDENTIFY                 0xEC
#define ATA_CMD_SECURITY_SET_PASSWORD    0xF1
#define ATA_CMD_SECURITY_ERASE_PREPARE   0xF3
#define ATA_CMD_SECURITY_ERASE_UNIT      0xF4
#define ATA_IDENTIFY_WORDS               256
#define ATA_SEC_SUPPORTED                0x0001
#define ATA_SEC_ENABLED                  0x0002
#define ATA_SEC_LOCKED                   0x0004
#define ATA_SEC_FROZEN                   0x0008
#define ATA_SEC_COUNT_EXPIRED            0x0010
#define ATA_SEC_ENHANCED                 0x0020
/* Required user password for ATA Security on Windows 8+ / WinPE stacks */
#define WIN_ATA_SE_PASSWORD              "AutoATAWindowsString12345678901"

/* Parameters to the target (file or device) */
typedef struct target_t {
	char *path;	// string with path to device or file
    HANDLE file;	// file descriptor
	LONGLONG size;	// the full size to work
	LONGLONG offset;	// offset to start
	LONGLONG omit;	// the number of bytes to skip at the end
	LONGLONG ptr; // pointer to position in file
	LONGLONG blocks;	// number of full blocks
	int leftbytes;	// number of bytes afte last full block
	int type;	// 0 = physical drive
} target_t;

/* Options for the wiping or verification process */
typedef struct config_t {
	LONGLONG bs;	// size of blocks in bytes
	int bs64;	// size of blocks in 64 bit chunks (=bs/8)
	int btg;	// number of blocks to check for guessing
	BYTE value;	// value to write and/or verify
	ULONGLONG value64;	// value expanded to 64 bits = 8 bytes
	BYTE *block;	// block to write
} config_t;

/* To handle bad blocks */
typedef struct badblocks_t {
	int read;	// read errors
	int write;	// write errors
	int diff;	// different from value
	int max;	// maximum number of bad block allowed
	int retry;	// how many read/write retries before handled as bad
} badblocks_t;

/* Shared state for parallel workers */
typedef struct shared_work_t {
	target_t *target;
	const config_t *conf;
	badblocks_t *badblocks;
	CRITICAL_SECTION lock;
	volatile LONG abort;
	volatile LONGLONG done_blocks;
	int mode;	// WORK_WIPE_ALL / WORK_SELECTIVE / WORK_VERIFY
	int writable;
	int nthreads;
} shared_work_t;

/* Per-thread work range */
typedef struct worker_arg_t {
	shared_work_t *shared;
	LONGLONG start_block;
	LONGLONG end_block;
} worker_arg_t;

/* Print help text */
void help(const int r) {
	printf(
		"\n"
		"              000\n"
		"              000\n"
		"              000\n"
		"00000000  0000000\n"
		"   0000  0000 000\n"
		"  0000   000  000\n"
		" 0000    0000 000\n"
		"00000000  0000000 for Windows\n"
		"\n"
		"v%s\n"
		"\n"
		"Wipe drive or file\n"
		"\n"
		"Usage:\n"
		"zd-win.exe [OPTIONS] TARGET \n"
		"(or zd-win.exe -h for this help)\n"
		"\n"
		"TARGET:\n"
		"    Physical drive or file\n"
		"\n"
		"OPTIONS (optional):\n"
		"    -a : overwrite all bytes, do not check if already wiped\n"
		"    -b BLOCK_SIZE : block size for read and write (default is 4096, n*4096 <= 1048576)\n"
		"    -c VALUE : write this byte given in hex instead of 0\n"
		"    -e BYTES : number of bytes to omit at the end of the target (default is 0)\n"
		"    -f : firmware secure erase / sanitize (SATA or NVMe flash), fallback to selective wipe\n"
		"    -g BLOCKS : guess if target is clean, BLOCKS is the number of blocks to check\n"
		"    -m MAX_BAD_BLOCKS : abort after bad blocks (default: 200)\n"
		"    -o OFFSET : skip OFFSET bytes at the beginning of the target (default: 0)\n"
		"    -r MAX_RETRIES : maximum retries after read or write error (default: 200)\n"
		"    -t THREADS : worker threads for wipe/verify (default: 2 x CPU count, max 64)\n"
		"    -v : verify, do not wipe\n"
		"    -x : 2-pass wipe (1st pass writes random bytes)\n"
		"\n"
		"Example:\n"
		"zd-win.exe \\\\.\\PHYSICALDRIVE2\n"
		"\n"
		"Disclaimer:\n"
		"The author is not responsible for any loss of data.\n"
		"Obviously, this tool is dangerous as it is designed to erase data.\n"
		"\n"
		"Author: Markus Thilo\n"
		"License: GPL-3\n"
		"This CLI tool is part of the Wiper project:\n"
		"https://codeberg.org/markusthilo/Wiper\n"
		"\n", VERSION
	);
	exit(r);
}

/* Close target */
void close_target(const target_t *target) {
	if ( target->type == 0 && !DeviceIoControl(
		target->file,
		IOCTL_DISK_UPDATE_PROPERTIES,
		NULL,
		0,
		NULL,
		0,
		NULL,
		NULL
	) ) printf("\nWarning: could not update %s\n", target->path);
	if ( !CloseHandle(target->file) )
		fprintf(stderr, "\nWarning: could not close %s\n", target->path);
}

/* Set file pointer */
void set_pointer(target_t *target, const LONGLONG offset) {
	LARGE_INTEGER moveto;	// win still is not a real 64 bit system...
	moveto.QuadPart = target->ptr + offset;
	if ( !SetFilePointerEx(target->file, moveto, NULL, FILE_BEGIN) ) {
		fprintf(stderr, "Error: could not point to position %lld in %s\n",
			target->ptr + offset, target->path);
		close_target(target);
		exit(1);
	}
}

/* Set file pointer to offset */
void reset_pointer(target_t *target) {
	LARGE_INTEGER moveto;
	moveto.QuadPart = target->offset;
	if ( !SetFilePointerEx(target->file, moveto, NULL, FILE_BEGIN) ) {
		fprintf(stderr, "Error: could not point to the offset %lld of %s\n",
			target->offset, target->path);
		close_target(target);
		exit(1);
	}
	target->ptr = target->offset;
}

/* Check if block is wiped */
int check_block(const ULONGLONG *block, const config_t *conf){
	for (int i=0; i<conf->bs64; i++) if ( block[i] != conf->value64 ) return -1;
	return 0;
}

/* Check if given quantity of bytes is wiped */
int check_bytes(const BYTE *block, const config_t *conf, const LONGLONG bs){
	for (int i=0; i<bs; i++) if ( block[i] != conf->value ) return -1;
	return 0;
}

/* Print bad blocks to stderr */
void bad_blocks_error(const badblocks_t *badblocks) {
	fprintf(stderr, ": found ");
	if ( badblocks->write > 0 ) fprintf(stderr, "%d write error(s) occured, ", badblocks->write);
	if ( badblocks->read > 0 ) fprintf(stderr, "%d read error(s) occured, ", badblocks->read);
	if ( badblocks->diff > 0 ) fprintf(stderr, "%d differing block(s), ", badblocks->diff);
}

/* Check for too many bad blocks */
void check_max_bad_blocks(target_t *target, const badblocks_t *badblocks) {
	if ( badblocks->read + badblocks->write + badblocks->diff <= badblocks->max ) return;
	close_target(target);
	fprintf(stderr, "\nError");
	bad_blocks_error(badblocks);
	fprintf(stderr, "aborting\n");
	exit(1);
}

/* Reset bad blocks counters to 0 */
void reset_badblocks(badblocks_t *badblocks) {
	badblocks->read = 0;
	badblocks->write = 0;
	badblocks->diff = 0;
}

/* Handle unwiped block */
void wipe_error(target_t *target, badblocks_t *badblocks) {
	badblocks->diff++;	// increase wipe errors
	check_max_bad_blocks(target, badblocks);
}

/* Handle read error */
void read_error(target_t *target, const config_t *conf, badblocks_t *badblocks, const LONGLONG bs) {
	DWORD ret;	// to check the returned number of bytes
	BYTE *block = malloc(bs);
	for (int pass=0; pass<badblocks->retry; pass++) {	// loop retries
		set_pointer(target, 0);
		if ( ReadFile(target->file, block, bs, &ret, NULL) && ret == bs ) {
			free(block);
			return;
		}
	}
	free(block);
	badblocks->read++;	// increase read errors
	check_max_bad_blocks(target, badblocks);
	set_pointer(target, bs);	// point to next block
}

/* Handle write error */
void write_error(target_t *target, const config_t *conf, badblocks_t *badblocks, const LONGLONG bs) {
	DWORD ret;	// to check the returned number of bytes
	for (int pass=0; pass<badblocks->retry; pass++) {	// loop retries
		set_pointer(target, 0);
		if ( WriteFile(target->file, conf->block, bs, &ret, NULL) && ret == bs ) return;
	}
	badblocks->write++;	// increase write errors
	check_max_bad_blocks(target, badblocks);
	set_pointer(target, bs);	// point to next block
}

/* Print target, block size, offset, left bytes and value */
void print_parameters(target_t *target, const config_t *conf) {
	printf(" %s\nBlock size: %lld bytes\nOffset: %lld bytes\nOmit at end: %lld bytes\nByte value: 0x%02x\n",
		target->path, conf->bs, target->offset, target->omit, conf->value);
}

/* Print human readable size */
void print_size(const LONGLONG size) {
	if ( size < 0x400LL ) printf("%lld bytes", size);
	else if ( size < 0x100000LL ) printf("%lld KiB", size>>10);
	else if ( size < 0x40000000LL ) printf("%lld MiB", size>>20);
	else if ( size < 0x10000000000LL ) printf("%lld GiB", size>>30);
	else if ( size < 0x4000000000000LL ) printf("%lld TiB", size>>40);
	else printf("%lld PiB", size>>50);
}

/* Print time */
void print_time(time_t t) {
	int hours = (int)(t / 3600);
	t -= hours * 3600;
	int minutes = (int)(t / 60);
	int seconds = (int)(t - minutes * 60);
	printf("%02d:%02d:%02d", hours, minutes, seconds);
}

/* Print time pass took */
void print_proc_time(const time_t start_time) {
	printf(" took ");
	print_time(time(NULL) - start_time);
	printf("\n");
}

static int spin_idx = 0;
static const char spin_chars[] = "|/-\\";

/* Print progress — flush every call; caller should invoke about once per second */
time_t print_progress(const target_t *target, const time_t start_time) {
	float percent = target->size > 0 ? (float)(target->ptr * 100) / (float)target->size : 0;
	char spin = spin_chars[spin_idx++ & 3];
	printf("\r... %d%%, ", (int)percent);
	print_size(target->ptr);
	printf(" / ");
	print_size(target->size);
	printf(", ");
	time_t passed = time(NULL) - start_time;
	print_time(passed);
	if ( percent > 0 ) {
		time_t remain = (time_t)((passed * (100.0 - percent)) / percent);
		printf(", ETA ");
		print_time(remain);
	} else
		printf(", ETA --:--:--");
	printf(" %c   ", spin);
	fflush(stdout);
	return time(NULL);
}

/* Default worker count: 2 x logical CPUs, capped */
int default_workers(void) {
	SYSTEM_INFO si;
	int n;
	GetSystemInfo(&si);
	n = (int)si.dwNumberOfProcessors * 2;
	if ( n < 1 ) n = 1;
	if ( n > MAX_WORKERS ) n = MAX_WORKERS;
	return n;
}

/* Open another handle on the same target for a worker thread */
HANDLE open_worker_handle(const target_t *target, int writable) {
	HANDLE h;
	if ( writable )
		h = CreateFile(
			target->path,
			FILE_READ_DATA | FILE_WRITE_DATA,
			FILE_SHARE_READ | FILE_SHARE_WRITE,
			NULL,
			OPEN_EXISTING,
			FILE_FLAG_NO_BUFFERING | FILE_FLAG_WRITE_THROUGH,
			NULL
		);
	else
		h = CreateFile(
			target->path,
			FILE_READ_DATA,
			FILE_SHARE_READ | FILE_SHARE_WRITE,
			NULL,
			OPEN_EXISTING,
			FILE_FLAG_NO_BUFFERING,
			NULL
		);
	return h;
}

/* Positioned read at absolute file offset */
int pread_abs(HANDLE h, void *buf, DWORD len, LONGLONG abs_off, DWORD *ret) {
	OVERLAPPED ov;
	memset(&ov, 0, sizeof(ov));
	ov.Offset = (DWORD)(abs_off & 0xFFFFFFFF);
	ov.OffsetHigh = (DWORD)((abs_off >> 32) & 0xFFFFFFFF);
	return ReadFile(h, buf, len, ret, &ov) && *ret == len;
}

/* Positioned write at absolute file offset */
int pwrite_abs(HANDLE h, const void *buf, DWORD len, LONGLONG abs_off, DWORD *ret) {
	OVERLAPPED ov;
	memset(&ov, 0, sizeof(ov));
	ov.Offset = (DWORD)(abs_off & 0xFFFFFFFF);
	ov.OffsetHigh = (DWORD)((abs_off >> 32) & 0xFFFFFFFF);
	return WriteFile(h, buf, len, ret, &ov) && *ret == len;
}

/* Thread-safe bad-block bump; sets abort if over max */
void worker_bad(shared_work_t *shared, int kind) {
	int over = 0;
	EnterCriticalSection(&shared->lock);
	if ( kind == 0 ) shared->badblocks->read++;
	else if ( kind == 1 ) shared->badblocks->write++;
	else shared->badblocks->diff++;
	if ( shared->badblocks->read + shared->badblocks->write + shared->badblocks->diff
		> shared->badblocks->max )
		over = 1;
	LeaveCriticalSection(&shared->lock);
	if ( over ) InterlockedExchange(&shared->abort, 1);
}

/* Worker thread: process [start_block, end_block) */
DWORD WINAPI worker_main(LPVOID arg) {
	worker_arg_t *wa = (worker_arg_t *)arg;
	shared_work_t *shared = wa->shared;
	const config_t *conf = shared->conf;
	target_t *target = shared->target;
	HANDLE h;
	BYTE *rbuf;
	DWORD ret;
	LONGLONG bc;

	h = open_worker_handle(target, shared->writable);
	if ( h == INVALID_HANDLE_VALUE ) {
		worker_bad(shared, shared->mode == WORK_VERIFY ? 0 : 1);
		InterlockedExchange(&shared->abort, 1);
		return 1;
	}
	rbuf = (BYTE *)_aligned_malloc((size_t)conf->bs, 4096);
	if ( !rbuf ) {
		CloseHandle(h);
		worker_bad(shared, 0);
		InterlockedExchange(&shared->abort, 1);
		return 1;
	}

	for ( bc = wa->start_block; bc < wa->end_block; bc++ ) {
		LONGLONG abs_off;
		int pass, ok;
		if ( InterlockedCompareExchange(&shared->abort, 0, 0) ) break;
		abs_off = target->offset + bc * conf->bs;

		if ( shared->mode == WORK_WIPE_ALL ) {
			ok = 0;
			for ( pass = 0; pass < shared->badblocks->retry; pass++ ) {
				if ( pwrite_abs(h, conf->block, (DWORD)conf->bs, abs_off, &ret) ) {
					ok = 1;
					break;
				}
			}
			if ( !ok ) worker_bad(shared, 1);
		} else if ( shared->mode == WORK_SELECTIVE ) {
			ok = 0;
			for ( pass = 0; pass < shared->badblocks->retry; pass++ ) {
				if ( pread_abs(h, rbuf, (DWORD)conf->bs, abs_off, &ret) ) {
					ok = 1;
					break;
				}
			}
			if ( !ok ) {
				worker_bad(shared, 0);
			} else if ( check_block((ULONGLONG *)rbuf, conf) == -1 ) {
				ok = 0;
				for ( pass = 0; pass < shared->badblocks->retry; pass++ ) {
					if ( pwrite_abs(h, conf->block, (DWORD)conf->bs, abs_off, &ret) ) {
						ok = 1;
						break;
					}
				}
				if ( !ok ) worker_bad(shared, 1);
			}
		} else {	/* WORK_VERIFY */
			ok = 0;
			for ( pass = 0; pass < shared->badblocks->retry; pass++ ) {
				if ( pread_abs(h, rbuf, (DWORD)conf->bs, abs_off, &ret) ) {
					ok = 1;
					break;
				}
			}
			if ( !ok ) worker_bad(shared, 0);
			else if ( check_block((ULONGLONG *)rbuf, conf) == -1 ) worker_bad(shared, 2);
		}
		InterlockedIncrement64(&shared->done_blocks);
	}

	_aligned_free(rbuf);
	CloseHandle(h);
	return 0;
}

/* Print progress from shared done_blocks */
void print_shared_progress(shared_work_t *shared, time_t start_time) {
	target_t snap = *shared->target;
	LONGLONG done = InterlockedCompareExchange64(&shared->done_blocks, 0, 0);
	snap.ptr = done * shared->conf->bs;
	if ( snap.ptr > snap.size ) snap.ptr = snap.size;
	print_progress(&snap, start_time);
}

/* Run block-range work across nthreads workers; handle leftbytes on this thread */
void run_parallel(target_t *target, const config_t *conf, badblocks_t *badblocks,
	time_t start_time, int mode, int nthreads) {
	shared_work_t shared;
	HANDLE threads[MAX_WORKERS];
	worker_arg_t args[MAX_WORKERS];
	LONGLONG blocks = target->blocks;
	int i, n, writable;
	DWORD wait;

	writable = (mode != WORK_VERIFY);
	if ( nthreads < 1 ) nthreads = 1;
	if ( nthreads > MAX_WORKERS ) nthreads = MAX_WORKERS;
	if ( blocks > 0 && blocks < nthreads ) nthreads = (int)blocks;
	if ( blocks == 0 ) nthreads = 0;

	memset(&shared, 0, sizeof(shared));
	shared.target = target;
	shared.conf = conf;
	shared.badblocks = badblocks;
	shared.mode = mode;
	shared.writable = writable;
	shared.nthreads = nthreads;
	InitializeCriticalSection(&shared.lock);

	if ( nthreads > 0 )
		printf("Threads: %d\n", nthreads);
	fflush(stdout);

	n = 0;
	if ( blocks > 0 && nthreads > 0 ) {
		LONGLONG chunk = blocks / nthreads;
		LONGLONG rem = blocks % nthreads;
		LONGLONG next = 0;
		for ( i = 0; i < nthreads; i++ ) {
			LONGLONG take = chunk + (i < rem ? 1 : 0);
			args[i].shared = &shared;
			args[i].start_block = next;
			args[i].end_block = next + take;
			next += take;
			threads[i] = CreateThread(NULL, 0, worker_main, &args[i], 0, NULL);
			if ( threads[i] == NULL ) {
				fprintf(stderr, "Error: could not create worker thread %d\n", i);
				InterlockedExchange(&shared.abort, 1);
				break;
			}
			n++;
		}
		while ( n > 0 ) {
			wait = WaitForMultipleObjects(n, threads, TRUE, 1000);
			print_shared_progress(&shared, start_time);
			if ( wait != WAIT_TIMEOUT ) break;
		}
		for ( i = 0; i < n; i++ ) {
			WaitForSingleObject(threads[i], INFINITE);
			CloseHandle(threads[i]);
		}
	}

	/* Remainder bytes after full blocks — single-threaded on main handle */
	if ( !shared.abort && target->leftbytes > 0 ) {
		DWORD ret;
		LONGLONG abs_off = target->offset + target->blocks * conf->bs;
		if ( mode == WORK_WIPE_ALL ) {
			int ok = 0, pass;
			for ( pass = 0; pass < badblocks->retry; pass++ ) {
				if ( pwrite_abs(target->file, conf->block, target->leftbytes, abs_off, &ret) ) {
					ok = 1;
					break;
				}
			}
			if ( !ok ) {
				badblocks->write++;
				if ( badblocks->read + badblocks->write + badblocks->diff > badblocks->max )
					InterlockedExchange(&shared.abort, 1);
			}
		} else {
			BYTE *rbuf = malloc(target->leftbytes);
			int ok = 0, pass;
			if ( rbuf ) {
				for ( pass = 0; pass < badblocks->retry; pass++ ) {
					if ( pread_abs(target->file, rbuf, target->leftbytes, abs_off, &ret) ) {
						ok = 1;
						break;
					}
				}
				if ( !ok ) {
					badblocks->read++;
				} else if ( check_bytes(rbuf, conf, target->leftbytes) == -1 ) {
					if ( mode == WORK_SELECTIVE ) {
						ok = 0;
						for ( pass = 0; pass < badblocks->retry; pass++ ) {
							if ( pwrite_abs(target->file, conf->block, target->leftbytes, abs_off, &ret) ) {
								ok = 1;
								break;
							}
						}
						if ( !ok ) badblocks->write++;
					} else
						badblocks->diff++;
				}
				free(rbuf);
			} else
				badblocks->read++;
			if ( badblocks->read + badblocks->write + badblocks->diff > badblocks->max )
				InterlockedExchange(&shared.abort, 1);
		}
	}

	target->ptr = target->size;
	print_progress(target, start_time);
	DeleteCriticalSection(&shared.lock);

	if ( shared.abort ) {
		fprintf(stderr, "\nError");
		bad_blocks_error(badblocks);
		fprintf(stderr, "aborting\n");
		close_target(target);
		exit(1);
	}
}

/* Wipe target, overwrite all (multi-threaded) */
void wipe_all(target_t *target, const config_t *conf, badblocks_t *badblocks,
	time_t start_time, int nthreads) {
	run_parallel(target, conf, badblocks, start_time, WORK_WIPE_ALL, nthreads);
}

/* Selective page-wise wipe (multi-threaded) */
void wipe_selective(target_t *target, const config_t *conf, badblocks_t *badblocks,
	time_t start_time, int nthreads) {
	run_parallel(target, conf, badblocks, start_time, WORK_SELECTIVE, nthreads);
}

/* Full verify (multi-threaded) */
void verify_all(target_t *target, const config_t *conf, badblocks_t *badblocks,
	time_t start_time, int nthreads) {
	run_parallel(target, conf, badblocks, start_time, WORK_VERIFY, nthreads);
}

/* Query STORAGE_BUS_TYPE of an open disk handle */
int get_bus_type(HANDLE h, STORAGE_BUS_TYPE *bus) {
	BYTE buf[sizeof(STORAGE_DEVICE_DESCRIPTOR) + 512];
	STORAGE_PROPERTY_QUERY query;
	STORAGE_DEVICE_DESCRIPTOR *desc = (STORAGE_DEVICE_DESCRIPTOR *)buf;
	DWORD ret = 0;
	memset(&query, 0, sizeof(query));
	memset(buf, 0, sizeof(buf));
	query.PropertyId = StorageDeviceProperty;
	query.QueryType = PropertyStandardQuery;
	if ( !DeviceIoControl(h, IOCTL_STORAGE_QUERY_PROPERTY,
		&query, sizeof(query), buf, sizeof(buf), &ret, NULL) )
		return -1;
	*bus = desc->BusType;
	return 0;
}

/* Human-readable bus name */
const char *bus_name(STORAGE_BUS_TYPE bus) {
	switch (bus) {
		case BusTypeAta: return "ATA";
		case BusTypeSata: return "SATA";
		case BusTypeNvme: return "NVMe";
		case BusTypeScsi: return "SCSI";
		case BusTypeSas: return "SAS";
		case BusTypeUsb: return "USB";
		default: return "unknown";
	}
}

/* Offload erase via IOCTL_STORAGE_REINITIALIZE_MEDIA (NVMe sanitize / crypto erase) */
int storage_reinitialize(HANDLE h, ULONG method, ULONG timeout_sec) {
	STORAGE_REINITIALIZE_MEDIA media;
	DWORD ret = 0;
	memset(&media, 0, sizeof(media));
	media.Version = sizeof(media);
	media.Size = sizeof(media);
	media.TimeoutInSeconds = timeout_sec;
	media.SanitizeOption.SanitizeMethod = method;
	media.SanitizeOption.DisallowUnrestrictedSanitizeExit = 0;
	if ( DeviceIoControl(h, IOCTL_STORAGE_REINITIALIZE_MEDIA,
		&media, sizeof(media), NULL, 0, &ret, NULL) )
		return 0;
	/* Older Windows: NULL input buffer */
	if ( method == StorageSanitizeMethodDefault
		&& DeviceIoControl(h, IOCTL_STORAGE_REINITIALIZE_MEDIA,
			NULL, 0, NULL, 0, &ret, NULL) )
		return 0;
	return -1;
}

/* Send ATA command with optional 512-byte data buffer (in or out) */
int ata_pass_through(HANDLE h, BYTE cmd, USHORT flags, BYTE *data512, ULONG timeout_sec) {
	BYTE buf[sizeof(ATA_PASS_THROUGH_EX) + 512];
	ATA_PASS_THROUGH_EX *pte = (ATA_PASS_THROUGH_EX *)buf;
	IDEREGS *ir;
	DWORD ret = 0;
	DWORD buflen = sizeof(ATA_PASS_THROUGH_EX);
	memset(buf, 0, sizeof(buf));
	pte->Length = sizeof(ATA_PASS_THROUGH_EX);
	pte->AtaFlags = ATA_FLAGS_DRDY_REQUIRED;
	pte->TimeOutValue = timeout_sec ? timeout_sec : 10;
	if ( flags & (ATA_FLAGS_DATA_IN | ATA_FLAGS_DATA_OUT) ) {
		pte->AtaFlags |= flags;
		pte->DataTransferLength = 512;
		pte->DataBufferOffset = sizeof(ATA_PASS_THROUGH_EX);
		buflen = sizeof(ATA_PASS_THROUGH_EX) + 512;
		if ( (flags & ATA_FLAGS_DATA_OUT) && data512 )
			memcpy(buf + sizeof(ATA_PASS_THROUGH_EX), data512, 512);
	}
	ir = (IDEREGS *)pte->CurrentTaskFile;
	ir->bCommandReg = cmd;
	ir->bDriveHeadReg = 0xA0;
	if ( !DeviceIoControl(h, IOCTL_ATA_PASS_THROUGH, buf, buflen, buf, buflen, &ret, NULL) )
		return -1;
	if ( pte->CurrentTaskFile[6] & 0x01 )	/* ERR bit in status */
		return -1;
	if ( (flags & ATA_FLAGS_DATA_IN) && data512 )
		memcpy(data512, buf + sizeof(ATA_PASS_THROUGH_EX), 512);
	return 0;
}

/* ATA IDENTIFY DEVICE -> 256 words */
int ata_identify(HANDLE h, USHORT *id) {
	BYTE data[512];
	if ( ata_pass_through(h, ATA_CMD_IDENTIFY, ATA_FLAGS_DATA_IN, data, 30) != 0 )
		return -1;
	memcpy(id, data, 512);
	return 0;
}

/* Estimate secure-erase timeout in seconds from IDENTIFY words 89/90 */
ULONG ata_erase_timeout(const USHORT *id, int enhanced) {
	USHORT raw = enhanced ? id[90] : id[89];
	ULONG minutes;
	if ( raw == 0 || raw == 0xFFFF ) minutes = 508;
	else minutes = (ULONG)raw * 2;
	if ( minutes < 2 ) minutes = 2;
	return minutes * 60 + 60;	/* +1 min slack */
}

/* ATA SECURITY SET PASSWORD + ERASE PREPARE + ERASE UNIT (hdparm-like) */
int ata_secure_erase(HANDLE h, const USHORT *id) {
	BYTE pwd[512];
	USHORT status = id[128];
	int enhanced = (status & ATA_SEC_ENHANCED) ? 1 : 0;
	ULONG timeout;
	if ( !(status & ATA_SEC_SUPPORTED) ) {
		printf("ATA security feature set not supported\n");
		return -1;
	}
	if ( status & ATA_SEC_FROZEN ) {
		printf("ATA security is frozen (BIOS/OS lock); cannot secure-erase\n");
		return -1;
	}
	if ( status & ATA_SEC_LOCKED ) {
		printf("ATA security is locked; cannot secure-erase\n");
		return -1;
	}
	if ( status & ATA_SEC_COUNT_EXPIRED ) {
		printf("ATA security erase count expired\n");
		return -1;
	}
	timeout = ata_erase_timeout(id, enhanced);
	printf("ATA secure erase (%s), timeout up to %lu s...\n",
		enhanced ? "enhanced" : "normal", (unsigned long)timeout);
	fflush(stdout);
	memset(pwd, 0, sizeof(pwd));
	/* SET PASSWORD: user identifier (bit0=0), high capability (bit1=0) */
	pwd[0] = 0x00;
	strncpy((char *)(pwd + 2), WIN_ATA_SE_PASSWORD, 32);
	if ( !(status & ATA_SEC_ENABLED) ) {
		if ( ata_pass_through(h, ATA_CMD_SECURITY_SET_PASSWORD,
			ATA_FLAGS_DATA_OUT, pwd, 60) != 0 ) {
			printf("ATA SECURITY SET PASSWORD failed (WinPE may be required on Windows 8+)\n");
			return -1;
		}
	}
	if ( ata_pass_through(h, ATA_CMD_SECURITY_ERASE_PREPARE, 0, NULL, 60) != 0 ) {
		printf("ATA SECURITY ERASE PREPARE failed\n");
		return -1;
	}
	/* ERASE UNIT: bit1 selects enhanced erase when supported */
	pwd[0] = enhanced ? 0x02 : 0x00;
	if ( ata_pass_through(h, ATA_CMD_SECURITY_ERASE_UNIT,
		ATA_FLAGS_DATA_OUT, pwd, timeout) != 0 ) {
		printf("ATA SECURITY ERASE UNIT failed\n");
		return -1;
	}
	printf("ATA secure erase completed\n");
	return 0;
}

/*
 * Firmware flash wipe for SATA/NVMe (like hdparm secure-erase / nvme sanitize).
 * Returns 0 on success, -1 if unavailable (caller should fall back to selective wipe).
 */
int flash_secure_erase(target_t *target) {
	STORAGE_BUS_TYPE bus = BusTypeUnknown;
	USHORT id[ATA_IDENTIFY_WORDS];
	if ( target->type != 0 ) {
		printf("Not a physical drive; firmware erase not applicable\n");
		return -1;
	}
	if ( target->offset != 0 || target->omit != 0 ) {
		printf("Offset/omit set; firmware erase is whole-disk only\n");
		return -1;
	}
	if ( get_bus_type(target->file, &bus) != 0 )
		printf("Warning: could not query bus type\n");
	else
		printf("Bus type: %s\n", bus_name(bus));
	fflush(stdout);

	/* Prefer IOCTL_STORAGE_REINITIALIZE_MEDIA (NVMe sanitize / crypto erase) */
	if ( bus == BusTypeNvme || bus == BusTypeUnknown || bus == BusTypeScsi
		|| bus == BusTypeSas || bus == BusTypeSata || bus == BusTypeAta ) {
		printf("Trying IOCTL_STORAGE_REINITIALIZE_MEDIA (crypto erase)...\n");
		fflush(stdout);
		if ( storage_reinitialize(target->file, StorageSanitizeMethodCryptoErase, 7200) == 0 ) {
			printf("Device sanitize (crypto erase) completed\n");
			return 0;
		}
		printf("Trying IOCTL_STORAGE_REINITIALIZE_MEDIA (block erase)...\n");
		fflush(stdout);
		if ( storage_reinitialize(target->file, StorageSanitizeMethodBlockErase, 7200) == 0 ) {
			printf("Device sanitize (block erase) completed\n");
			return 0;
		}
		printf("Trying IOCTL_STORAGE_REINITIALIZE_MEDIA (default)...\n");
		fflush(stdout);
		if ( storage_reinitialize(target->file, StorageSanitizeMethodDefault, 7200) == 0 ) {
			printf("Device reinitialize/sanitize completed\n");
			return 0;
		}
	}

	/* SATA/ATA: hdparm-style SECURITY ERASE UNIT */
	if ( bus == BusTypeAta || bus == BusTypeSata || bus == BusTypeUnknown
		|| bus == BusTypeScsi || bus == BusTypeSas ) {
		printf("Trying ATA IDENTIFY / SECURITY ERASE...\n");
		fflush(stdout);
		if ( ata_identify(target->file, id) == 0 ) {
			if ( ata_secure_erase(target->file, id) == 0 )
				return 0;
		} else
			printf("ATA IDENTIFY failed (not an ATA/SATA pass-through device?)\n");
	}

	printf("Firmware secure erase / sanitize not available on this device/OS\n");
	return -1;
}

/* Convert value of a command line argument to integer >= 0, return -1 if NULL */
int uint_arg(const char *value, const char arg) {
	if ( value == NULL ) return -1;
	int res = atoi(value);
	if ( res >= 1 ) return res;
	if ( strcmp(value, "0") == 0 ) return 0;
	fprintf(stderr, "Error: -%c needs an unsigned integer value\n", arg);
	exit(1);
}

/* Convert value of a command line argument to longlong integer >= 0, return -1 if NULL */
LONGLONG ull_arg(const char *value, const char arg) {
	if ( value == NULL ) return -1;
	LONGLONG res = atoll(value);
	if ( res >= 1 ) return res;
	if ( strcmp(value, "0") == 0 ) return 0;
	fprintf(stderr, "Error: -%c needs an unsigned integer value (bytes)\n", arg);
	exit(1);
}

/* Main function - program starts here */
int main(int argc, char **argv) {
	if ( ( argc > 1 )	// show help
	&& ( ( ( argv[1][0] == '-' ) && ( argv[1][1] == '-' ) && ( argv[1][2] == 'h' ) )
	|| ( ( argv[1][0] == '-' ) && ( argv[1][1] == 'h' ) ) ) ) help(0);
	else if ( argc < 2 ) help(1);	// also show help if no argument is given but return with exit(1)
	char opt;	// command line options
	target_t target;	// drive or file
	config_t conf;	// options for wipe process
	conf.bs = 4096; // default block size on normal = selective wipe
	badblocks_t badblocks;	// to abort after n bad blocks
	int todo = 0;	// 0 = selective, 1 = all, 2 = 2pass, 3 = verify, 4 = guess, 5 = secure erase
	int nthreads = default_workers();	// parallel workers for wipe/verify
	time_t start_time;	// to measure
	char *barg = NULL, *carg = NULL, *earg = NULL, *garg = NULL, *marg = NULL, *oarg = NULL, *rarg = NULL, *targ = NULL;
	while ((opt = getopt(argc, argv, "ab:c:e:fg:m:o:r:t:vx")) != -1)	// command line arguments
		switch (opt) {
			case 'a': if ( todo == 0 ) { todo = 1; conf.bs = 65536; break; }
			case 'x': if ( todo == 0 ) { todo = 2; conf.bs = 65536; break; }
			case 'v': if ( todo == 0 ) { todo = 3; conf.bs = 65536; break; }
			case 'g': if ( todo == 0 ) { todo = 4; conf.bs = 65536; garg = optarg; break; }
			case 'f': if ( todo == 0 ) { todo = 5; break; }	// keep page-size default for selective fallback
				fprintf(stderr, "Error: too many arguments\n");
				exit(1);
			case 'b': barg = optarg; break;	// get blocksize
			case 'c': carg = optarg; break;	// get value to write and/or verify
			case 'e': earg = optarg; break;	// get value for bytes skip at the end of target
			case 'm': marg = optarg; break;	// get value for max bad blocks
			case 'o': oarg = optarg; break;	// get value for offset from the beginning of target
			case 'r': rarg = optarg; break;	// get value for max retries
			case 't': targ = optarg; break;	// worker threads
			case '?': fprintf(stderr, "Error: unknown option -%c, try zd-win.exe -h for help\n", optopt);
				exit(1);
			default: help(1);
		}
	if ( argc != optind+1 ) {	// check if there is one input file
		fprintf(stderr, "Error: a valid target device or file is required\n");
		exit(1);
	}
	target.path = argv[optind];
	conf.btg = uint_arg(garg, 'g');	// number of blocks to check for guessing option -g
	int bvalue = uint_arg(barg, 'b');
	if ( bvalue > 0 ) {
		if ( bvalue < 4096 || bvalue > 1048576 || bvalue % 4096 != 0 ) {
			fprintf(stderr, "Error: block size has to be n * 4096, >=4096 and <=1048576\n");
			exit(1);
		}
		conf.bs = bvalue;
	}
	conf.bs64 = conf.bs >> 3;	// number of 64 bit blocks = block size / 8
	conf.block = malloc(conf.bs);
	conf.value = 0;	//	default is to wipe with zeros
	conf.value64 = 0;
	if ( carg != NULL ) {
		unsigned long int cvalue = strtoul(carg, NULL, 16);
		if ( cvalue > 0xff ) {	// check for 8 bits
			fprintf(stderr, "Error: value has to be inbetween 0 and 0xff\n");
			exit(1);
		}
		conf.value = (BYTE) cvalue;
		memset(&conf.value64, conf.value, sizeof(conf.value64));
	}
	badblocks.max = uint_arg(marg, 'm');	// tolerated number of errors
	if ( badblocks.max < 0 ) badblocks.max = 200;	// default
	badblocks.retry = uint_arg(rarg, 'r');	// max retries for read/write operations
	if ( badblocks.retry < 0 ) badblocks.retry = 200;	// default
	{
		int tvalue = uint_arg(targ, 't');
		if ( tvalue == 0 ) {
			fprintf(stderr, "Error: -t needs at least 1 thread\n");
			exit(1);
		}
		if ( tvalue > 0 ) {
			if ( tvalue > MAX_WORKERS ) tvalue = MAX_WORKERS;
			nthreads = tvalue;
		}
	}
	target.offset = ull_arg(oarg, 'o');	// byte offset to start
	if ( target.offset < 0 ) target.offset = 0;	// default
	if ( target.offset % 4096 != 0 ) {
		fprintf(stderr, "Error: offset has to be n * 4096\n");
		exit(1);
	}
	target.omit = ull_arg(earg, 'e');	// bytes to omit at end of target
	if ( target.omit < 0 ) target.omit = 0;	// default
	if ( target.omit % 4096 != 0 ) {
		fprintf(stderr, "Error: bytes to omit at end of target has to be n * 4096\n");
		exit(1);
	}
	if ( todo == 3 || todo == 4 )	// verify (-v) or guess (-g) — read only
		target.file = CreateFile(
			target.path,
			FILE_READ_DATA,
			FILE_SHARE_READ | FILE_SHARE_WRITE,
			NULL,
			OPEN_EXISTING,
			FILE_FLAG_NO_BUFFERING,
			NULL
		); else
		target.file = CreateFile(	// wipe / secure-erase (+ selective fallback)
			target.path,
			FILE_READ_DATA | FILE_WRITE_DATA,
			FILE_SHARE_READ | FILE_SHARE_WRITE,
			NULL,
			OPEN_EXISTING,
			FILE_FLAG_NO_BUFFERING | FILE_FLAG_WRITE_THROUGH,
			NULL
		);
	if ( target.file == INVALID_HANDLE_VALUE ) {
		fprintf(stderr, "Error: could not open %s\n", target.path);
		exit(1);
	}
	LARGE_INTEGER filesize;	// get size of file or drive
	if ( GetFileSizeEx(target.file, &filesize) ) {
		target.size = filesize.QuadPart;
		target.type = 1;
	} else {
		DISK_GEOMETRY_EX dge;	// disk?
		if ( DeviceIoControl(
			target.file,
			IOCTL_DISK_GET_DRIVE_GEOMETRY_EX,
			NULL,
			0,
			&dge,
			sizeof(dge),
			NULL,
			NULL
		) )  {
			target.size = dge.DiskSize.QuadPart;
			target.type = 0;
		} else {
			fprintf(stderr, "Error: could not determin size of %s\n", target.path);
			exit(1);
		}
		if ( todo != 3 && todo != 4 && !DeviceIoControl(
			target.file,
			IOCTL_DISK_DELETE_DRIVE_LAYOUT,
			NULL,
			0,
			NULL,
			0,
			NULL,
			NULL
		) ) {
			fprintf(stderr, "Error: could not delete drive layout of %s\n", target.path);
			exit(1);
		}
	}
	target.size -= target.offset + target.omit;
	if ( target.size <= 0 ) {
		fprintf(stderr, "Error: nothing left inbetween offset and bytes to spare at the end of target\n");
		exit(1);
	}
	if ( todo == 4 && target.size <= conf.bs * conf.btg << 1 ) {
		printf("Warning: target is to small for guessing / -g, using full verify / -v\n");
		todo = 3;
	}
	target.blocks = target.size / conf.bs;	// full blocks
	target.leftbytes = target.size % conf.bs;
	target.ptr = 0;
	reset_pointer(&target);
	reset_badblocks(&badblocks);
	memset(conf.block, conf.value, conf.bs);
	time(&start_time);
	/* Pattern buffer must be sector-aligned for FILE_FLAG_NO_BUFFERING workers */
	{
		BYTE *aligned = (BYTE *)_aligned_malloc((size_t)conf.bs, 4096);
		if ( !aligned ) {
			fprintf(stderr, "Error: could not allocate aligned block buffer\n");
			exit(1);
		}
		memcpy(aligned, conf.block, (size_t)conf.bs);
		free(conf.block);
		conf.block = aligned;
	}
	switch (todo) {
		case 0:	// normal/selective wipe
			printf("Purging blocks/pages of");
			print_parameters(&target, &conf);
			wipe_selective(&target, &conf, &badblocks, start_time, nthreads);
			printf("\nDone, wiping");
			break;
		case 1:	// wipe all blocks (-a)
			printf("Erasing all data of");
			print_parameters(&target, &conf);
			wipe_all(&target, &conf, &badblocks, start_time, nthreads);
			printf("\nDone, wiping");
			break;
		case 2:	// 2-pass wipe (-x)
			printf("Erasing (2x) all data of");
			print_parameters(&target, &conf);
			printf("Wipe pass 1 of 2\n");
			for (int i=0; i<conf.bs; i++) conf.block[i] = (BYTE)rand();
			wipe_all(&target, &conf, &badblocks, start_time, nthreads);
			printf("\n1st pass");
			print_proc_time(start_time);
			if ( badblocks.read + badblocks.write + badblocks.diff > 0 ) {
				fprintf(stderr, "Warning");
				bad_blocks_error(&badblocks);
				fprintf(stderr, "continuing anyway\n");
				fflush(stderr);
			}
			reset_pointer(&target);
			reset_badblocks(&badblocks);
			time(&start_time);
			memset(conf.block, conf.value, conf.bs);
			printf("Wipe pass 2 of 2\n");
			wipe_all(&target, &conf, &badblocks, start_time, nthreads);
			printf("\nDone, 2nd pass");
			break;
		case 3:	// verify (-v)
			printf("Probing for differing bytes in");
			print_parameters(&target, &conf);
			verify_all(&target, &conf, &badblocks, start_time, nthreads);
			printf("\nDone, verification");
			break;
		case 4:	// guess (-g)
			printf("Checking %d blocks of", conf.btg);
			print_parameters(&target, &conf);
			DWORD ret;	// to check the returned number of bytes
			ULONGLONG *block = malloc(conf.bs);
			clock_t now = print_progress(&target, start_time);
			LONGLONG qt = target.size / conf.btg;
			for (LONGLONG bc=0; bc<conf.btg; bc++) {
				set_pointer(&target, qt * bc);
				if ( !ReadFile(target.file, block, conf.bs, &ret, NULL) || ret != conf.bs )
					read_error(&target, &conf, &badblocks, conf.bs);
				else if ( check_block(block, &conf) == -1 ) wipe_error(&target, &badblocks);
				if ( time(NULL) > now ) {
					float percent = (float)(bc * 100) / (float)conf.btg;
					char spin = spin_chars[spin_idx++ & 3];
					printf("\r... %d%%, %lld / %d blocks, ", (int)percent, bc, conf.btg);
					time_t passed = time(NULL) - start_time;
					print_time(passed);
					if ( percent > 0 ) {
						time_t remain = (time_t)((passed * (100.0 - percent)) / percent);
						printf(", ETA ");
						print_time(remain);
					} else
						printf(", ETA --:--:--");
					printf(" %c   ", spin);
					fflush(stdout);
					now = time(NULL);
				}
			}
			printf("\nDone, check");
			break;
		case 5:	// firmware secure erase / sanitize (-f), fallback to selective wipe
			printf("Firmware secure erase / sanitize of");
			print_parameters(&target, &conf);
			if ( flash_secure_erase(&target) == 0 ) {
				printf("Done, firmware secure erase");
				break;
			}
			printf("Falling back to selective page-wise wipe\n");
			fflush(stdout);
			reset_pointer(&target);
			reset_badblocks(&badblocks);
			time(&start_time);
			wipe_selective(&target, &conf, &badblocks, start_time, nthreads);
			printf("\nDone, wiping");
			break;
		default:	// something went very wrong when arriving here
			fprintf(stderr, "Error: unimplemented task / option (todo = %d)\n", todo);
			exit(1);
	}
	print_proc_time(start_time);
	close_target(&target);
	if ( badblocks.read + badblocks.write + badblocks.diff > 0 ) {
		fprintf(stderr, "Warning");
		bad_blocks_error(&badblocks);
		fprintf(stderr, "target is not clean\n");
		exit(1);
	}
	if ( todo == 3 ) printf("Verification was successful\n");
	else if ( todo == 4 ) printf("%d verified blocks were clean\n", conf.btg);
	exit(0);
}
