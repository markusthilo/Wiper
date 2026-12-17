/* zd */
/* Written for POSIX / Linux + gcc */
/* Author: Markus Thilo */
/* E-mail: markus.thilo@gmail.com */
/* License: MIT */

/* Version */
const char *VERSION = "1.0.0_Beta_2026-12-01";

#define _GNU_SOURCE
#include <stdlib.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <time.h>
#include <sys/stat.h>
#include <sys/ioctl.h>
#include <linux/fs.h>
#include <linux/hdreg.h>
#include <scsi/sg.h>
#include <linux/nvme_ioctl.h>

#define MIN_BS           4096
#define MAX_BS           (16 * 1024 * 1024)	/* 16 MiB */
#define IO_BATCH_TARGET  (1 * 1024 * 1024)	/* aim ~1 MiB per write syscall */
#define IO_BATCH_MAX_BLKS 64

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

#define NVME_ADMIN_FORMAT_NVM            0x80
#define NVME_ADMIN_SANITIZE_NVM          0x84
#define NVME_SANACT_BLOCK_ERASE          0x2
#define NVME_SANACT_CRYPTO_ERASE         0x4

/* Parameters to the target (file or device) */
typedef struct target_t {
	char *path;
	int fd;
	int64_t size;
	int64_t offset;
	int64_t omit;
	int64_t ptr;
	int64_t blocks;
	int leftbytes;
	int type;	/* 0 = block device, 1 = file */
} target_t;

/* Options for the wiping or verification process */
typedef struct config_t {
	int64_t bs;
	int bs64;
	int btg;
	uint8_t value;
	uint64_t value64;
	uint8_t *block;
} config_t;

/* To handle bad blocks */
typedef struct badblocks_t {
	int read;
	int write;
	int diff;
	int max;
	int retry;
} badblocks_t;

static int spin_idx = 0;
static const char spin_chars[] = "|/-\\";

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
		"00000000  0000000 for Linux\n"
		"\n"
		"v%s\n"
		"\n"
		"Wipe drive or file\n"
		"\n"
		"Usage:\n"
		"zd [OPTIONS] TARGET \n"
		"(or zd -h for this help)\n"
		"\n"
		"TARGET:\n"
		"    Block device or file (e.g. /dev/sdb, /dev/nvme0n1)\n"
		"\n"
		"OPTIONS (optional):\n"
		"    -a : overwrite every byte with 0x00 (no firmware erase, no empty-page skip)\n"
		"    -b BLOCK_SIZE : I/O size (default 4096; n*4096, max 16MiB).\n"
		"         Speed tips: HDD/NVMe full wipe often faster with -b 65536..1048576;\n"
		"         SSD selective wipe: keep page size (4096/8192). Prefer -f when supported.\n"
		"    -e BYTES : number of bytes to omit at the end of the target (default is 0)\n"
		"    -f : firmware secure erase / sanitize only (error if unavailable; whole disk)\n"
		"    -g BLOCKS : guess if target is clean, BLOCKS is the number of blocks to check\n"
		"    -m MAX_BAD_BLOCKS : abort after bad blocks (default: 200)\n"
		"    -o OFFSET : skip OFFSET bytes at the beginning of the target (default: 0)\n"
		"    -r MAX_RETRIES : maximum retries after read or write error (default: 200)\n"
		"    -v : verify every byte is 0x00, do not wipe\n"
		"    -x : 2-pass wipe (1st pass random, 2nd pass 0x00)\n"
		"\n"
		"Default (no -a/-f/-x/-v/-g):\n"
		"    Selectively overwrite non-empty pages/blocks with 0x00.\n"
		"    Firmware secure erase / sanitize is only tried with -f.\n"
		"\n"
		"Example:\n"
		"zd -a -b 1048576 /dev/sdb\n"
		"\n"
		"WARNING:\n"
		"This is a dangerous tool designed to erase data without undo.\n"
		"Selecting the wrong TARGET destroys that data permanently.\n"
		"The author is not responsible for any loss of data.\n"
		"See DISCLAIMER distributed with Wiper.\n"
		"\n"
		"Author: Markus Thilo\n"
		"License: MIT\n"
		"This CLI tool is part of the Wiper project:\n"
		"https://codeberg.org/markusthilo/Wiper\n"
		"\n", VERSION
	);
	exit(r);
}

/* Close target */
void close_target(const target_t *target) {
	if ( target->type == 0 )
		ioctl(target->fd, BLKRRPART);	/* best-effort: reread partition table */
	if ( close(target->fd) != 0 )
		fprintf(stderr, "\nWarning: could not close %s\n", target->path);
}

/* Set file pointer relative to current ptr */
void set_pointer(target_t *target, const int64_t offset) {
	int64_t position = target->ptr + offset;
	if ( lseek(target->fd, position, SEEK_SET) < 0 ) {
		fprintf(stderr, "Error: could not point to position %lld in %s\n",
			(long long)position, target->path);
		close_target(target);
		exit(1);
	}
}

/* Set file pointer to offset */
void reset_pointer(target_t *target) {
	if ( lseek(target->fd, target->offset, SEEK_SET) < 0 ) {
		fprintf(stderr, "Error: could not point to the offset %lld of %s\n",
			(long long)target->offset, target->path);
		close_target(target);
		exit(1);
	}
	target->ptr = target->offset;
}

/* Check if block is wiped */
int check_block(const uint64_t *block, const config_t *conf) {
	for (int i = 0; i < conf->bs64; i++)
		if ( block[i] != conf->value64 ) return -1;
	return 0;
}

/* Check if given quantity of bytes is wiped */
int check_bytes(const uint8_t *block, const config_t *conf, const int64_t bs) {
	for (int64_t i = 0; i < bs; i++)
		if ( block[i] != conf->value ) return -1;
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
	badblocks->diff++;
	check_max_bad_blocks(target, badblocks);
}

/* Handle read error (single-threaded paths) */
void read_error(target_t *target, const config_t *conf, badblocks_t *badblocks, const int64_t bs) {
	(void)conf;
	uint8_t *block = malloc((size_t)bs);
	for (int pass = 0; pass < badblocks->retry; pass++) {
		set_pointer(target, 0);
		if ( read(target->fd, block, (size_t)bs) == bs ) {
			free(block);
			return;
		}
	}
	free(block);
	badblocks->read++;
	check_max_bad_blocks(target, badblocks);
	set_pointer(target, bs);
}

/* Handle write error (single-threaded paths) */
void write_error(target_t *target, const config_t *conf, badblocks_t *badblocks, const int64_t bs) {
	for (int pass = 0; pass < badblocks->retry; pass++) {
		set_pointer(target, 0);
		if ( write(target->fd, conf->block, (size_t)bs) == bs ) return;
	}
	badblocks->write++;
	check_max_bad_blocks(target, badblocks);
	set_pointer(target, bs);
}

/* Print target, block size, offset, left bytes (fill is always 0x00) */
void print_parameters(target_t *target, const config_t *conf) {
	printf(" %s\nBlock size: %lld bytes\nOffset: %lld bytes\nOmit at end: %lld bytes\nOverwrite byte: 0x00\n",
		target->path, (long long)conf->bs, (long long)target->offset,
		(long long)target->omit);
}

/* Print human readable size */
void print_size(const int64_t size) {
	if ( size < 0x400LL ) printf("%lld bytes", (long long)size);
	else if ( size < 0x100000LL ) printf("%lld KiB", (long long)(size >> 10));
	else if ( size < 0x40000000LL ) printf("%lld MiB", (long long)(size >> 20));
	else if ( size < 0x10000000000LL ) printf("%lld GiB", (long long)(size >> 30));
	else if ( size < 0x4000000000000LL ) printf("%lld TiB", (long long)(size >> 40));
	else printf("%lld PiB", (long long)(size >> 50));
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

/* Advise sequential access; ignore failures (files/devices vary). */
void advise_sequential(const target_t *target) {
	posix_fadvise(target->fd, target->offset, target->size, POSIX_FADV_SEQUENTIAL);
	posix_fadvise(target->fd, target->offset, target->size, POSIX_FADV_NOREUSE);
}

/* Push dirty pages toward the device without a full fsync barrier. */
void push_writes(const target_t *target, int64_t from_abs, int64_t len) {
	if ( len <= 0 ) return;
#if defined(SYNC_FILE_RANGE_WRITE)
	sync_file_range(target->fd, from_abs, len, SYNC_FILE_RANGE_WRITE);
#else
	(void)target; (void)from_abs; (void)len;
#endif
}

/* Build a tiled write buffer (pattern repeated) up to IO_BATCH_TARGET. */
uint8_t *make_batch_buf(const config_t *conf, int64_t *batch_bytes_out) {
	int64_t nblocks, batch, i;
	uint8_t *buf = NULL;
	nblocks = IO_BATCH_TARGET / conf->bs;
	if ( nblocks < 1 ) nblocks = 1;
	if ( nblocks > IO_BATCH_MAX_BLKS ) nblocks = IO_BATCH_MAX_BLKS;
	batch = nblocks * conf->bs;
	if ( posix_memalign((void **)&buf, 4096, (size_t)batch) != 0 || !buf )
		return NULL;
	/* Tile conf->block (0x00 or random pattern for -x) */
	for ( i = 0; i < batch; i += conf->bs )
		memcpy(buf + i, conf->block, (size_t)conf->bs);
	*batch_bytes_out = batch;
	return buf;
}

/* Wipe target: overwrite every byte with 0x00 (single-threaded, batched I/O) */
void wipe_all(target_t *target, const config_t *conf, badblocks_t *badblocks,
	time_t start_time) {
	time_t now = print_progress(target, start_time);
	int64_t bc = 0, batch_bytes = 0, since_push = 0, push_every;
	uint8_t *batch = NULL;
	advise_sequential(target);
	reset_pointer(target);
	batch = make_batch_buf(conf, &batch_bytes);
	push_every = batch_bytes > 0 ? batch_bytes * 8 : conf->bs * 64;

	while ( bc < target->blocks ) {
		int64_t left_blocks = target->blocks - bc;
		int64_t this_bytes = conf->bs;
		const uint8_t *src = conf->block;
		if ( batch && left_blocks * conf->bs >= conf->bs ) {
			int64_t n = left_blocks;
			if ( n * conf->bs > batch_bytes ) n = batch_bytes / conf->bs;
			this_bytes = n * conf->bs;
			src = batch;
		}
		if ( write(target->fd, src, (size_t)this_bytes) != this_bytes ) {
			/* Fall back one block at a time for the failed span */
			int64_t end = bc + this_bytes / conf->bs;
			set_pointer(target, 0);
			for ( ; bc < end; bc++ ) {
				if ( write(target->fd, conf->block, (size_t)conf->bs) != conf->bs )
					write_error(target, conf, badblocks, conf->bs);
				target->ptr += conf->bs;
			}
		} else {
			bc += this_bytes / conf->bs;
			target->ptr += this_bytes;
			since_push += this_bytes;
			if ( since_push >= push_every ) {
				push_writes(target, target->ptr - since_push, since_push);
				since_push = 0;
			}
		}
		if ( time(NULL) > now )
			now = print_progress(target, start_time);
	}
	if ( since_push > 0 )
		push_writes(target, target->ptr - since_push, since_push);
	if ( target->leftbytes > 0 ) {
		if ( write(target->fd, conf->block, (size_t)target->leftbytes) != target->leftbytes )
			write_error(target, conf, badblocks, target->leftbytes);
		target->ptr += target->leftbytes;
	}
	fdatasync(target->fd);
	free(batch);
	print_progress(target, start_time);
}

/* Selective page-wise wipe: only rewrite non-zero pages (single-threaded) */
void wipe_selective(target_t *target, const config_t *conf, badblocks_t *badblocks,
	time_t start_time) {
	uint8_t *rbuf = NULL;
	time_t now = print_progress(target, start_time);
	int64_t bc;
	advise_sequential(target);
	if ( posix_memalign((void **)&rbuf, 4096, (size_t)conf->bs) != 0 || !rbuf ) {
		fprintf(stderr, "Error: could not allocate read buffer\n");
		close_target(target);
		exit(1);
	}
	reset_pointer(target);
	for ( bc = 0; bc < target->blocks; bc++ ) {
		if ( read(target->fd, rbuf, (size_t)conf->bs) != conf->bs )
			read_error(target, conf, badblocks, conf->bs);
		else if ( check_block((uint64_t *)rbuf, conf) == -1 ) {
			set_pointer(target, 0);
			if ( write(target->fd, conf->block, (size_t)conf->bs) != conf->bs )
				write_error(target, conf, badblocks, conf->bs);
		}
		target->ptr += conf->bs;
		if ( time(NULL) > now )
			now = print_progress(target, start_time);
	}
	if ( target->leftbytes > 0 ) {
		if ( read(target->fd, rbuf, (size_t)target->leftbytes) != target->leftbytes )
			read_error(target, conf, badblocks, target->leftbytes);
		else if ( check_bytes(rbuf, conf, target->leftbytes) == -1 ) {
			set_pointer(target, 0);
			if ( write(target->fd, conf->block, (size_t)target->leftbytes) != target->leftbytes )
				write_error(target, conf, badblocks, target->leftbytes);
		}
		target->ptr += target->leftbytes;
	}
	fdatasync(target->fd);
	free(rbuf);
	print_progress(target, start_time);
}

/* Full verify every byte is 0x00 (single-threaded) */
void verify_all(target_t *target, const config_t *conf, badblocks_t *badblocks,
	time_t start_time) {
	uint8_t *rbuf = NULL;
	time_t now = print_progress(target, start_time);
	int64_t bc;
	advise_sequential(target);
	if ( posix_memalign((void **)&rbuf, 4096, (size_t)conf->bs) != 0 || !rbuf ) {
		fprintf(stderr, "Error: could not allocate read buffer\n");
		close_target(target);
		exit(1);
	}
	reset_pointer(target);
	for ( bc = 0; bc < target->blocks; bc++ ) {
		if ( read(target->fd, rbuf, (size_t)conf->bs) != conf->bs )
			read_error(target, conf, badblocks, conf->bs);
		else if ( check_block((uint64_t *)rbuf, conf) == -1 )
			wipe_error(target, badblocks);
		target->ptr += conf->bs;
		if ( time(NULL) > now )
			now = print_progress(target, start_time);
	}
	if ( target->leftbytes > 0 ) {
		if ( read(target->fd, rbuf, (size_t)target->leftbytes) != target->leftbytes )
			read_error(target, conf, badblocks, target->leftbytes);
		else if ( check_bytes(rbuf, conf, target->leftbytes) == -1 )
			wipe_error(target, badblocks);
		target->ptr += target->leftbytes;
	}
	free(rbuf);
	print_progress(target, start_time);
}

/* True if path looks like an NVMe namespace */
int is_nvme_path(const char *path) {
	return strstr(path, "nvme") != NULL;
}

/* ATA16 SG_IO pass-through with optional 512-byte data */
int ata_sg_io(int fd, uint8_t cmd, int data_out, uint8_t *data512, unsigned timeout_sec) {
	uint8_t cdb[16];
	uint8_t sense[32];
	sg_io_hdr_t io;
	memset(cdb, 0, sizeof(cdb));
	memset(sense, 0, sizeof(sense));
	memset(&io, 0, sizeof(io));
	/* ATA PASS-THROUGH (16) */
	cdb[0] = 0x85;
	cdb[1] = data_out ? (3 << 1) : (2 << 1);	/* protocol: PIO data-out / data-in */
	if ( data512 ) {
		cdb[1] |= 0x01;	/* T_DIR / extend bits as needed */
		cdb[2] = 0x0e;	/* BYT_BLOK=1, T_LENGTH=2 (sector count) */
		cdb[6] = 1;	/* sector count = 1 */
	} else {
		cdb[1] = (3 << 1);	/* non-data */
		cdb[2] = 0;
	}
	if ( !data_out && data512 )
		cdb[2] |= 0x08;	/* T_DIR=1 (from device) for data-in */
	cdb[14] = cmd;
	io.interface_id = 'S';
	io.cmd_len = sizeof(cdb);
	io.mx_sb_len = sizeof(sense);
	io.sbp = sense;
	io.cmdp = cdb;
	io.timeout = (timeout_sec ? timeout_sec : 10) * 1000;
	if ( data512 ) {
		io.dxfer_direction = data_out ? SG_DXFER_TO_DEV : SG_DXFER_FROM_DEV;
		io.dxfer_len = 512;
		io.dxferp = data512;
	} else {
		io.dxfer_direction = SG_DXFER_NONE;
	}
	if ( ioctl(fd, SG_IO, &io) < 0 ) return -1;
	if ( io.status || io.host_status || (io.driver_status & 0x7f) ) return -1;
	return 0;
}

/* ATA IDENTIFY DEVICE */
int ata_identify(int fd, uint16_t *id) {
	uint8_t data[512];
	memset(data, 0, sizeof(data));
	if ( ata_sg_io(fd, ATA_CMD_IDENTIFY, 0, data, 30) != 0 ) {
		/* Fallback: HDIO_GET_IDENTITY (legacy, truncated) */
		struct hd_driveid hid;
		memset(&hid, 0, sizeof(hid));
		if ( ioctl(fd, HDIO_GET_IDENTITY, &hid) < 0 ) return -1;
		memcpy(id, &hid, sizeof(hid) < 512 ? sizeof(hid) : 512);
		return 0;
	}
	memcpy(id, data, 512);
	return 0;
}

/* Estimate secure-erase timeout in seconds from IDENTIFY words 89/90 */
unsigned ata_erase_timeout(const uint16_t *id, int enhanced) {
	uint16_t raw = enhanced ? id[90] : id[89];
	unsigned minutes;
	if ( raw == 0 || raw == 0xFFFF ) minutes = 508;
	else minutes = (unsigned)raw * 2;
	if ( minutes < 2 ) minutes = 2;
	return minutes * 60 + 60;
}

/* ATA SECURITY SET PASSWORD + ERASE PREPARE + ERASE UNIT (hdparm-like) */
int ata_secure_erase(int fd, const uint16_t *id) {
	uint8_t pwd[512];
	uint16_t status = id[128];
	int enhanced = (status & ATA_SEC_ENHANCED) ? 1 : 0;
	unsigned timeout;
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
	printf("ATA secure erase (%s), timeout up to %u s...\n",
		enhanced ? "enhanced" : "normal", timeout);
	fflush(stdout);
	memset(pwd, 0, sizeof(pwd));
	/* empty user password (hdparm --security-set-pass NULL) */
	pwd[0] = 0x00;
	if ( !(status & ATA_SEC_ENABLED) ) {
		if ( ata_sg_io(fd, ATA_CMD_SECURITY_SET_PASSWORD, 1, pwd, 60) != 0 ) {
			printf("ATA SECURITY SET PASSWORD failed\n");
			return -1;
		}
	}
	if ( ata_sg_io(fd, ATA_CMD_SECURITY_ERASE_PREPARE, 0, NULL, 60) != 0 ) {
		printf("ATA SECURITY ERASE PREPARE failed\n");
		return -1;
	}
	pwd[0] = enhanced ? 0x02 : 0x00;
	if ( ata_sg_io(fd, ATA_CMD_SECURITY_ERASE_UNIT, 1, pwd, timeout) != 0 ) {
		printf("ATA SECURITY ERASE UNIT failed\n");
		return -1;
	}
	printf("ATA secure erase completed\n");
	return 0;
}

/* NVMe sanitize via NVME_IOCTL_ADMIN_CMD */
int nvme_sanitize(int fd, uint8_t sanact) {
	struct nvme_admin_cmd cmd;
	memset(&cmd, 0, sizeof(cmd));
	cmd.opcode = NVME_ADMIN_SANITIZE_NVM;
	cmd.cdw10 = sanact;	/* SANACT; AUSE=0 */
	cmd.timeout_ms = 0;	/* no timeout / driver default */
	if ( ioctl(fd, NVME_IOCTL_ADMIN_CMD, &cmd) < 0 ) return -1;
	return 0;
}

/* NVMe Format NVM with SES=1 (user data erase) */
int nvme_format_erase(int fd) {
	struct nvme_admin_cmd cmd;
	memset(&cmd, 0, sizeof(cmd));
	cmd.opcode = NVME_ADMIN_FORMAT_NVM;
	cmd.cdw10 = (1u << 9);	/* SES=1, LBAF=0 */
	cmd.timeout_ms = 0;
	if ( ioctl(fd, NVME_IOCTL_ADMIN_CMD, &cmd) < 0 ) return -1;
	return 0;
}

/*
 * Firmware flash wipe for SATA/NVMe (like hdparm secure-erase / nvme sanitize).
 * Returns 0 on success, -1 if unavailable. Used only with -f (no silent fallback).
 */
int flash_secure_erase(target_t *target) {
	uint16_t id[ATA_IDENTIFY_WORDS];
	if ( target->type != 0 ) {
		printf("Not a block device; firmware erase not applicable\n");
		return -1;
	}
	if ( target->offset != 0 || target->omit != 0 ) {
		printf("Offset/omit set; firmware erase is whole-disk only\n");
		return -1;
	}

	if ( is_nvme_path(target->path) ) {
		printf("Bus type: NVMe\n");
		fflush(stdout);
		printf("Trying NVMe sanitize (crypto erase)...\n");
		fflush(stdout);
		if ( nvme_sanitize(target->fd, NVME_SANACT_CRYPTO_ERASE) == 0 ) {
			printf("NVMe sanitize (crypto erase) completed\n");
			return 0;
		}
		printf("Trying NVMe sanitize (block erase)...\n");
		fflush(stdout);
		if ( nvme_sanitize(target->fd, NVME_SANACT_BLOCK_ERASE) == 0 ) {
			printf("NVMe sanitize (block erase) completed\n");
			return 0;
		}
		printf("Trying NVMe Format NVM (SES=1)...\n");
		fflush(stdout);
		if ( nvme_format_erase(target->fd) == 0 ) {
			printf("NVMe format erase completed\n");
			return 0;
		}
		printf("NVMe firmware erase failed\n");
		return -1;
	}

	printf("Bus type: ATA/SATA (or SCSI/SAT)\n");
	fflush(stdout);
	printf("Trying ATA IDENTIFY / SECURITY ERASE...\n");
	fflush(stdout);
	if ( ata_identify(target->fd, id) == 0 ) {
		if ( ata_secure_erase(target->fd, id) == 0 )
			return 0;
	} else
		printf("ATA IDENTIFY failed (not an ATA/SATA pass-through device?)\n");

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

/* Convert value of a command line argument to int64 >= 0, return -1 if NULL */
int64_t ull_arg(const char *value, const char arg) {
	if ( value == NULL ) return -1;
	int64_t res = atoll(value);
	if ( res >= 1 ) return res;
	if ( strcmp(value, "0") == 0 ) return 0;
	fprintf(stderr, "Error: -%c needs an unsigned integer value (bytes)\n", arg);
	exit(1);
}

/* Main function - program starts here */
int main(int argc, char **argv) {
	if ( ( argc > 1 )
	&& ( ( ( argv[1][0] == '-' ) && ( argv[1][1] == '-' ) && ( argv[1][2] == 'h' ) )
	|| ( ( argv[1][0] == '-' ) && ( argv[1][1] == 'h' ) ) ) ) help(0);
	else if ( argc < 2 ) help(1);

	char opt;
	target_t target;
	config_t conf;
	conf.bs = 4096;
	badblocks_t badblocks;
	int todo = 0;
	time_t start_time;
	char *barg = NULL, *earg = NULL, *garg = NULL, *marg = NULL, *oarg = NULL, *rarg = NULL;
	struct stat st;
	uint64_t blksize = 0;
	int flags;

	while ((opt = getopt(argc, argv, "ab:e:fg:m:o:r:vx")) != -1)
		switch (opt) {
			case 'a': if ( todo == 0 ) { todo = 1; break; }	/* default bs stays 4096 */
			case 'x': if ( todo == 0 ) { todo = 2; conf.bs = 65536; break; }
			case 'v': if ( todo == 0 ) { todo = 3; conf.bs = 65536; break; }
			case 'g': if ( todo == 0 ) { todo = 4; conf.bs = 65536; garg = optarg; break; }
			case 'f': if ( todo == 0 ) { todo = 5; break; }
				fprintf(stderr, "Error: too many arguments\n");
				exit(1);
			case 'b': barg = optarg; break;
			case 'e': earg = optarg; break;
			case 'm': marg = optarg; break;
			case 'o': oarg = optarg; break;
			case 'r': rarg = optarg; break;
			case '?': fprintf(stderr, "Error: unknown option -%c, try zd -h for help\n", optopt);
				exit(1);
			default: help(1);
		}
	if ( argc != optind + 1 ) {
		fprintf(stderr, "Error: a valid target device or file is required\n");
		exit(1);
	}
	target.path = argv[optind];
	conf.btg = uint_arg(garg, 'g');
	{
		int bvalue = uint_arg(barg, 'b');
		if ( bvalue > 0 ) {
			if ( bvalue < MIN_BS || bvalue > MAX_BS || bvalue % MIN_BS != 0 ) {
				fprintf(stderr, "Error: block size has to be n * %d, >=%d and <=%d\n",
					MIN_BS, MIN_BS, MAX_BS);
				exit(1);
			}
			conf.bs = bvalue;
		}
	}
	conf.bs64 = (int)(conf.bs >> 3);
	if ( posix_memalign((void **)&conf.block, 4096, (size_t)conf.bs) != 0 || !conf.block ) {
		fprintf(stderr, "Error: could not allocate aligned block buffer\n");
		exit(1);
	}
	conf.value = 0;	/* always overwrite / verify with 0x00 */
	conf.value64 = 0;
	badblocks.max = uint_arg(marg, 'm');
	if ( badblocks.max < 0 ) badblocks.max = 200;
	badblocks.retry = uint_arg(rarg, 'r');
	if ( badblocks.retry < 0 ) badblocks.retry = 200;
	target.offset = ull_arg(oarg, 'o');
	if ( target.offset < 0 ) target.offset = 0;
	if ( target.offset % 4096 != 0 ) {
		fprintf(stderr, "Error: offset has to be n * 4096\n");
		exit(1);
	}
	target.omit = ull_arg(earg, 'e');
	if ( target.omit < 0 ) target.omit = 0;
	if ( target.omit % 4096 != 0 ) {
		fprintf(stderr, "Error: bytes to omit at end of target has to be n * 4096\n");
		exit(1);
	}

	flags = O_DIRECT;
	if ( todo == 3 || todo == 4 ) flags |= O_RDONLY;
	else flags |= O_RDWR;
	target.fd = open(target.path, flags);
	if ( target.fd < 0 ) {
		/* Retry without O_DIRECT for odd filesystems / sizes */
		flags &= ~O_DIRECT;
		target.fd = open(target.path, flags);
	}
	if ( target.fd < 0 ) {
		fprintf(stderr, "Error: could not open %s: %s\n", target.path, strerror(errno));
		exit(1);
	}
	if ( fstat(target.fd, &st) < 0 ) {
		fprintf(stderr, "Error: could not stat %s\n", target.path);
		exit(1);
	}
	if ( S_ISBLK(st.st_mode) ) {
		if ( ioctl(target.fd, BLKGETSIZE64, &blksize) < 0 ) {
			fprintf(stderr, "Error: could not determin size of %s\n", target.path);
			exit(1);
		}
		target.size = (int64_t)blksize;
		target.type = 0;
	} else {
		target.size = (int64_t)st.st_size;
		target.type = 1;
	}
	target.size -= target.offset + target.omit;
	if ( target.size <= 0 ) {
		fprintf(stderr, "Error: nothing left inbetween offset and bytes to spare at the end of target\n");
		exit(1);
	}
	if ( todo == 4 && target.size <= conf.bs * conf.btg * 2 ) {
		printf("Warning: target is to small for guessing / -g, using full verify / -v\n");
		todo = 3;
	}
	target.blocks = target.size / conf.bs;
	target.leftbytes = (int)(target.size % conf.bs);
	target.ptr = 0;
	reset_pointer(&target);
	reset_badblocks(&badblocks);
	memset(conf.block, conf.value, (size_t)conf.bs);
	time(&start_time);

	switch (todo) {
		case 0:
			printf("Selective overwrite with 0x00 of");
			print_parameters(&target, &conf);
			wipe_selective(&target, &conf, &badblocks, start_time);
			printf("\nDone, selective wipe with 0x00");
			break;
		case 5:
			printf("Firmware secure erase / sanitize of");
			print_parameters(&target, &conf);
			fflush(stdout);
			if ( flash_secure_erase(&target) != 0 ) {
				fprintf(stderr, "Error: firmware secure erase / sanitize failed\n");
				close_target(&target);
				exit(1);
			}
			printf("Done, firmware secure erase / sanitize\n");
			break;
		case 1:
			printf("Full overwrite with 0x00 of");
			print_parameters(&target, &conf);
			wipe_all(&target, &conf, &badblocks, start_time);
			printf("\nDone, full overwrite with 0x00");
			break;
		case 2:
			printf("2-pass overwrite of");
			print_parameters(&target, &conf);
			printf("Wipe pass 1 of 2: random bytes\n");
			for (int i = 0; i < conf.bs; i++) conf.block[i] = (uint8_t)rand();
			wipe_all(&target, &conf, &badblocks, start_time);
			printf("\n1st pass (random)");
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
			memset(conf.block, conf.value, (size_t)conf.bs);
			printf("Wipe pass 2 of 2: overwrite with 0x00\n");
			wipe_all(&target, &conf, &badblocks, start_time);
			printf("\nDone, 2nd pass (0x00)");
			break;
		case 3:
			printf("Verifying all bytes are 0x00 in");
			print_parameters(&target, &conf);
			verify_all(&target, &conf, &badblocks, start_time);
			printf("\nDone, verification");
			break;
		case 4: {
			printf("Checking %d blocks of", conf.btg);
			print_parameters(&target, &conf);
			uint64_t *block = NULL;
			time_t now;
			int64_t qt;
			if ( posix_memalign((void **)&block, 4096, (size_t)conf.bs) != 0 || !block ) {
				fprintf(stderr, "Error: could not allocate buffer\n");
				exit(1);
			}
			now = print_progress(&target, start_time);
			qt = target.size / conf.btg;
			for (int64_t bc = 0; bc < conf.btg; bc++) {
				set_pointer(&target, qt * bc);
				if ( read(target.fd, block, (size_t)conf.bs) != conf.bs )
					read_error(&target, &conf, &badblocks, conf.bs);
				else if ( check_block(block, &conf) == -1 ) wipe_error(&target, &badblocks);
				if ( time(NULL) > now ) {
					float percent = (float)(bc * 100) / (float)conf.btg;
					char spin = spin_chars[spin_idx++ & 3];
					printf("\r... %d%%, %lld / %d blocks, ", (int)percent, (long long)bc, conf.btg);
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
			free(block);
			printf("\nDone, check");
			break;
		}
		default:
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
