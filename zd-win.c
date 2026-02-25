/* zd-win */
/* Written for Windows + MinGW-W64 */
/* Author: Markus Thilo */
/* E-mail: markus.thilo@gmail.com */
/* License: GPL-3 */

/* Version */
const char *VERSION = "1.4.0-rc1_2026-02-26";

#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <time.h>
#include <windows.h>
#include <winioctl.h>

/* Parameters to the target (file or device) */
typedef struct target_t {
	char *path;	// string with path to device or file
    HANDLE file;	// file descriptor
	LONGLONG size;	// the full size to work
	LONGLONG offset;	// offset to start
	LONGLONG left;	// the number of bytes to skip at the end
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
		"    Physical drive/file\n"
		"\n"
		"OPTIONS (optional):\n"
		"    -a : overwrite all bytes, do not check if already wiped\n"
		"    -b BLOCK_SIZE : block size for read and write (default is 4096, n*4096 <= 1048576)\n"
		"    -f VALUE : write this byte given in hex instead of 0\n"
		"    -g BLOCKS: guess if target is clean, BLOCKS is the number of blocks to check\n"
		"    -l BYTES : number of bytes to spare at the end of the target (default is 0)\n"
		"    -m MAX_BAD_BLOCKS : abort after bad blocks (default: 200)\n"
		"    -o OFFSET : skip OFFSET bytes at the beginning of the target (default: 0)\n"
		"    -r MAX_RETRIES : maximum retries after read or write error (default: 200)\n"
		"    -v : verify, do not wipe\n"
		"    -x : Two pass wipe (1st pass writes random bytes)\n"
		"\n"
		"Bad blocks will be listed as offset/[rwu]:\n"
		"    r: error occured while reading\n"
		"    w: error occured while writing\n"
		"    u: block is not wiped (unwiped)\n"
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
	if ( badblocks->write > 0 ) fprintf(stderr, "%d write error(s)\n", badblocks->write);
	if ( badblocks->read > 0 ) fprintf(stderr, "%d read error(s)\n", badblocks->read);
	if ( badblocks->diff > 0 ) fprintf(stderr, "%d unclean block(s)\n", badblocks->diff);
}

/* Check for too many bad blocks */
void check_max_bad_blocks(target_t *target, const badblocks_t *badblocks) {
	if ( badblocks->read + badblocks->write + badblocks->diff <= badblocks->max ) return;
	close_target(target);
	fprintf(stderr, "\nError: too many bad blocks:\n");
	bad_blocks_error(badblocks);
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
int read_error(target_t *target, const config_t *conf, badblocks_t *badblocks, const LONGLONG bs) {
	DWORD ret;	// to check the returned number of bytes
	BYTE *block = malloc(bs);
	for (int pass=0; pass<badblocks->retry; pass++) {	// loop retries
		set_pointer(target, 0);
		if ( ReadFile(target->file, block, bs, &ret, NULL) && ret == bs ) {
			free(block);
			return 0;
		}
	}
	free(block);
	badblocks->read++;	// increase read errors
	check_max_bad_blocks(target, badblocks);
	set_pointer(target, bs);	// point to next block
	return -1;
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
	printf(" %s\nBlock size: %lld\nOffset: %lld\nLeft bytes: %lld\nByte value: 0x%02x\n",
		target->path, conf->bs, target->offset, target->left, conf->value);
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
	int hours = t / 3600;
	t -= hours * 3600;
	int minutes = t / 60;
	t -= minutes * 60;
	printf("%02d:%02d:%02d", hours, minutes, t);
}

/* Print time pass took */
void print_proc_time(const time_t start_time) {
	printf(" took ");
	print_time(time(NULL) - start_time);
	printf("\n");
}

/* Print progress */
clock_t print_progress(const target_t *target, const time_t start_time) {
	float percent = (target->ptr * 100) / target->size;
	printf("\r... %d%%, ", (int)percent);
	print_size(target->ptr);
	printf(" / ");
	print_size(target->size);
	printf(", ");
	time_t passed = time(NULL) - start_time;
	print_time(passed);
	if  ( percent > 0 ) {
		time_t remain = ( passed * (100 - percent) ) / percent;
		printf(", ETA ");
		print_time(remain);
		printf("   ");
	} else printf("              ");
	fflush(stdout);
	return time(NULL);
}

/* Wipe target, overwrite all */
void wipe_all(target_t *target, const config_t *conf, badblocks_t *badblocks, time_t start_time) {
	DWORD ret;	// to check the returned number of bytes
	if ( target->size >= conf->bs ) {
		clock_t now = print_progress(target, start_time);
		for (LONGLONG bc=0; bc<target->blocks; bc++) {
			if ( !WriteFile(target->file, conf->block, conf->bs, &ret, NULL) || ret != conf->bs )
				write_error(target, conf, badblocks, conf->bs);
			if ( time(NULL) > now ) now = print_progress(target, start_time);
			target->ptr += conf->bs;
		}
	}
	if ( target->leftbytes > 0 )
		if ( !WriteFile(target->file, conf->block, target->leftbytes, &ret, NULL) || ret != target->leftbytes )
			write_error(target, conf, badblocks, target->leftbytes);
	target->ptr = target->size;
	print_progress(target, start_time);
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
	int todo = 0;	// 0 = selective wipe, 1 = all blocks, 2 = 2pass, 3 = verify
	time_t start_time;	// to measure
	char *garg = NULL, *barg = NULL, *farg = NULL, *larg = NULL, *marg = NULL, *oarg = NULL, *rarg = NULL;	// args
	while ((opt = getopt(argc, argv, "axvg:b:f:l:m:o:r:")) != -1)	// command line arguments
		switch (opt) {
			case 'a': if ( todo == 0 ) { todo = 1; conf.bs = 65536; break; }
			case 'x': if ( todo == 0 ) { todo = 2; conf.bs = 65536; break; }
			case 'v': if ( todo == 0 ) { todo = 3; conf.bs = 65536; break; }
			case 'g': if ( todo == 0 ) { todo = 4; conf.bs = 65536; garg = optarg; break; }
				fprintf(stderr, "Error: too many arguments\n");
				exit(1);
			case 'b': barg = optarg; break;	// get blocksize
	        case 'f': farg = optarg; break;	// get value to write and/or verify
			case 'l': larg = optarg; break;	// get value for bytes not to handle at end of target
			case 'm': marg = optarg; break;	// get value for max bad blocks
			case 'o': oarg = optarg; break;	// get value for offset
			case 'r': rarg = optarg; break;	// get value for max retries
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
	if  ( bvalue > 0 )
		if ( bvalue < 4096 || bvalue > 1048576 || bvalue % 4096 != 0 ) {
			fprintf(stderr, "Error: block size has to be n * 4096, >=4096 and <=1048576\n");
			exit(1);
		} else conf.bs = bvalue;
	conf.bs64 = conf.bs >> 3;	// number of 64 bit blocks = block size / 8
	conf.block = malloc(conf.bs);
	conf.value = 0;	//	default is to wipe with zeros
	conf.value64 = 0;
	if ( farg != NULL ) {
		unsigned long int fvalue = strtoul(farg, NULL, 16);
		if ( fvalue > 0xff ) {	// check for 8 bits
			fprintf(stderr, "Error: value has to be inbetween 0 and 0xff\n");
			exit(1);
		}
		conf.value = (BYTE) fvalue;
		memset(&conf.value64, conf.value, sizeof(conf.value64));
	}
	badblocks.max = uint_arg(marg, 'm');	// tolerated number of errors
	if ( badblocks.max < 0 ) badblocks.max = 200;	// default
	badblocks.retry = uint_arg(rarg, 'r');	// max retries for read/write operations
	if ( badblocks.retry < 0 ) badblocks.retry = 200;	// default
	target.offset = ull_arg(oarg, 'o');	// byte offset to start
	if ( target.offset < 0 ) target.offset = 0;	// default
	if ( target.offset % 4096 != 0 ) {
		fprintf(stderr, "Error: offset has to be n * 4096");
		exit(1);
	}
	target.left = ull_arg(larg, 'l');	// bytes left untouched at end of target
	if ( target.left < 0 ) target.left = 0;	// default
	if ( target.offset % 4096 != 0 ) {
		fprintf(stderr, "Error: bytes to spare at end of target has to be n * 4096\n");
		exit(1);
	}
	if ( todo > 2 )	// open to verify (-v) or guess (-g)
		target.file = CreateFile(	// open device/file to read
			target.path,
			FILE_READ_DATA,
			FILE_SHARE_READ,
			NULL,
			OPEN_EXISTING,
			0,
			NULL
		); else
		target.file = CreateFile(	// to read and write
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
		if ( todo < 3 && !DeviceIoControl(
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
	target.size -= target.offset + target.left;
	if ( target.size <= 0 ) {
		fprintf(stderr, "Error: nothing left inbetween offset and bytes to spare at the end of target\n");
		exit(1);
	}
	if ( todo == 4 && target.size <= conf.bs * conf.btg << 1 ) {
		printf("Target is to small for guessing / -g, using full verify / -v\n");
		todo = 3;
	}
	target.blocks = target.size / conf.bs;	// full blocks
	target.leftbytes = target.size % conf.bs;
	target.ptr = 0;
	reset_pointer(&target);
	reset_badblocks(&badblocks);
	memset(conf.block, conf.value, conf.bs);
	time(&start_time);
	switch (todo) {
		case 0:	// normal/selective wipe
			printf("Purging blocks/pages of");
			print_parameters(&target, &conf);
			reset_pointer(&target);
			if ( target.size >= conf.bs ) {
				ULONGLONG *block = malloc(conf.bs);
				DWORD ret;	// to check the returned number of bytes
				clock_t now = print_progress(&target, start_time);
				for (LONGLONG bc=0; bc<target.blocks; bc++) {
					if ( !ReadFile(target.file, block, conf.bs, &ret, NULL)
						|| ret != conf.bs
						|| check_block(block, &conf) == -1
					) {	// overwrite block/page
						set_pointer(&target, 0);
						OVERLAPPED overlapped = {0};
						overlapped.Offset = (DWORD)(target.ptr & 0xFFFFFFFF);
						overlapped.OffsetHigh = (DWORD)(target.ptr >> 32);
						if ( !WriteFile(target.file, conf.block, conf.bs, &ret, &overlapped) || ret != conf.bs )
							write_error(&target, &conf, &badblocks, conf.bs);
					}
					if ( time(NULL) > now ) now = print_progress(&target, start_time);
					target.ptr += conf.bs;
				}
				if ( target.leftbytes > 0 ) {
					BYTE *block = malloc(target.leftbytes);
					DWORD ret;	// to get number of returned bytes
					if ( !ReadFile(target.file, block, target.leftbytes, &ret, NULL)
						|| ret != target.leftbytes
						|| check_bytes(block, &conf, target.leftbytes) == -1
					) {	// overwrite block/page
						set_pointer(&target, 0);
						if ( !WriteFile(target.file, conf.block, target.leftbytes, &ret, NULL)
							|| ret != target.leftbytes ) write_error(&target, &conf, &badblocks, target.leftbytes);
					}
				}
			}
			target.ptr = target.size;
			print_progress(&target, start_time);
			printf("\nDone, wiping");
			break;
		case 1:	// wipe all blocks (-a)
			printf("Erasing all data of");
			print_parameters(&target, &conf);
			wipe_all(&target, &conf, &badblocks, start_time);
			printf("\nDone, wiping");
			break;
		case 2:	// 2-pass wipe (-x)
			printf("Erasing (2x) all data of");
			print_parameters(&target, &conf);
			printf("Wipe pass 1 of 2\n");
			for (int i=0; i<conf.bs; i++) conf.block[i] = (BYTE)rand();
			wipe_all(&target, &conf, &badblocks, start_time);
			printf("\n1st pass");
			print_proc_time(start_time);
			if ( badblocks.read + badblocks.write + badblocks.diff > 0 ) {
				fprintf(stderr, "Warning: bad blocks at 1st pass\n");
				bad_blocks_error(&badblocks);
				fflush(stderr);
			}
			reset_pointer(&target);
			reset_badblocks(&badblocks);
			time(&start_time);
			memset(conf.block, conf.value, conf.bs);
			printf("Wipe pass 2 of 2\n");
			wipe_all(&target, &conf, &badblocks, start_time);
			printf("\nDone, 2nd pass");
			break;
		case 3:	// verify (-v)
			printf("Looking for bytes that are not 0x%02x in", conf.value);
			print_parameters(&target, &conf);
			if ( target.size >= conf.bs ) {
				DWORD ret;	// to check the returned number of bytes
				ULONGLONG *block = malloc(conf.bs);
				clock_t now = print_progress(&target, start_time);
				for (LONGLONG bc=0; bc<target.blocks; bc++) {
					if ( ( !ReadFile(target.file, block, conf.bs, &ret, NULL) || ret != conf.bs )
						&& read_error(&target, &conf, &badblocks, conf.bs) == -1 ) {
							target.ptr += conf.bs;
							continue;
						}
					if ( check_block(block, &conf) == -1 ) wipe_error(&target, &badblocks);
					if ( time(NULL) > now ) now = print_progress(&target, start_time);
					target.ptr += conf.bs;
				}
			}
			if ( target.leftbytes > 0 ) {
				DWORD ret;	// to check the returned number of bytes
				BYTE *block = malloc(target.leftbytes);
				if ( ( !ReadFile(target.file, block, target.leftbytes, &ret, NULL) || ret != target.leftbytes )
					&& read_error(&target, &conf, &badblocks, target.leftbytes) == -1 ) break;
				if ( check_bytes(block, &conf, target.leftbytes) == -1 ) wipe_error(&target, &badblocks);
				target.ptr = target.size;
			}
			print_progress(&target, start_time);
			printf("\nDone, verification");
			break;
		case 4:	// guess (-g)
			printf("Guessing if target has been wiped:");
			print_parameters(&target, &conf);
			DWORD ret;	// to check the returned number of bytes
			ULONGLONG *block = malloc(conf.bs);
			clock_t now = print_progress(&target, start_time);
			LONGLONG qt = target.size / conf.btg;
			for (LONGLONG bc=0; bc<conf.btg; bc++) {
				set_pointer(&target, qt * bc);
				if ( ( !ReadFile(target.file, block, conf.bs, &ret, NULL) || ret != conf.bs )
					&& read_error(&target, &conf, &badblocks, conf.bs) == -1 ) continue;
				if ( check_block(block, &conf) == -1 ) wipe_error(&target, &badblocks);
				if ( time(NULL) > now ) {

					float percent = (bc * 100) / conf.btg;
					printf("\r... %d%%, %d / %d blocks, ", (int)percent, bc, conf.btg);
					time_t passed = time(NULL) - start_time;
					print_time(passed);
					if  ( percent > 0 ) {
						time_t remain = ( passed * (100 - percent) ) / percent;
						printf(", ETA ");
						print_time(remain);
					} else printf("              ");
					fflush(stdout);
					now = time(NULL);
				}
			}
			printf("\nDone, check");
			break;
		default:	// something went very wrong when arriving here
			fprintf(stderr, "Error: unimplemented task / option (todo = %d)\n", todo);
			exit(1);
	}
	print_proc_time(start_time);
	close_target(&target);
	if ( badblocks.read + badblocks.write + badblocks.diff > 0 ) {
		fprintf(stderr, "Error: ");
		bad_blocks_error(&badblocks);
		exit(1);
	}
	if ( todo == 3 ) printf("Verification was successful\n");
	else if ( todo == 4 ) printf("%d verified blocks were clean\n", conf.btg);
	exit(0);
}
