#!/usr/bin/env bash
# wiper.sh — Linux TUI for zd (same workflow as the Windows Wiper GUI)
# Author: Markus Thilo <markus.thilo@gmail.com>
# License: GPL-3
set -euo pipefail

APP_DIR="$(cd "$(dirname "$0")" && pwd)"
VERSION="1.0.0_Beta_2026-11-29"

# --- defaults (match config.toml / Windows GUI) ---
ZD="${APP_DIR}/zd"
LOCAL_PATH="${XDG_DATA_HOME:-$HOME/.local/share}/Wiper"
LOG_NAME_TMPL="%_wiper_log.txt"
KEEP_LOG_DAYS=30
ASSIGN_ATTEMPTS=10

TASK="sv"
WIPE_SSD_BS=4096
WIPE_HDD_BS=65536
VERIFY_BS=65536
W_OFFSET=0
W_OMIT=0
VG_OFFSET=13639680
VG_OMIT=2023424
G_BLOCKS=10000
MAX_ERRORS=200
MAX_RETRIES=200
CREATE="gpt"		# gpt | mbr | none
FS="exfat"		# exfat | ntfs | fat32 | ext4 | none
LABEL="Volume"
HEAD_LINE="This is the log of the wipe process"

TARGET=""
WIPE_BS=""
OFFSET=""
OMIT=""
LOG_FILE=""
SYSTEM_DISK=""

# --- colors (TTY only) ---
if [[ -t 1 ]]; then
	C_RESET=$'\033[0m'
	C_BOLD=$'\033[1m'
	C_DIM=$'\033[2m'
	C_RED=$'\033[31m'
	C_GREEN=$'\033[32m'
	C_YELLOW=$'\033[33m'
	C_CYAN=$'\033[36m'
else
	C_RESET=""; C_BOLD=""; C_DIM=""; C_RED=""; C_GREEN=""; C_YELLOW=""; C_CYAN=""
fi

die() { echo "${C_RED}Error:${C_RESET} $*" >&2; exit 1; }
info() { echo "${C_CYAN}$*${C_RESET}"; }
warn() { echo "${C_YELLOW}Warning:${C_RESET} $*"; }
ok() { echo "${C_GREEN}$*${C_RESET}"; }

need_root() {
	if [[ ${EUID:-$(id -u)} -ne 0 ]]; then
		die "Root privileges are required (run with sudo)."
	fi
}

find_zd() {
	if [[ -x "$ZD" ]]; then
		return 0
	fi
	if command -v zd >/dev/null 2>&1; then
		ZD="$(command -v zd)"
		return 0
	fi
	die "zd not found. Build it with ./make-bin.sh and place it next to wiper.sh"
}

# Disk that holds root filesystem (forbidden)
detect_system_disk() {
	local src maj min
	src="$(findmnt -n -o SOURCE / 2>/dev/null || true)"
	[[ -n "$src" ]] || { SYSTEM_DISK=""; return; }
	# Resolve to whole disk (e.g. /dev/nvme0n1p2 -> nvme0n1, /dev/sda1 -> sda)
	if command -v lsblk >/dev/null 2>&1; then
		SYSTEM_DISK="$(lsblk -no PKNAME "$src" 2>/dev/null | head -n1)"
		if [[ -z "$SYSTEM_DISK" ]]; then
			SYSTEM_DISK="$(lsblk -no NAME "$src" 2>/dev/null | head -n1)"
		fi
	fi
	SYSTEM_DISK="${SYSTEM_DISK%% *}"
}

list_drives() {
	# Fills DRIVE_NAME[] DRIVE_PATH[] DRIVE_INFO[] DRIVE_FORBIDDEN[]
	DRIVE_NAME=()
	DRIVE_PATH=()
	DRIVE_INFO=()
	DRIVE_FORBIDDEN=()

	local name size type model tran rota path forbidden info human root_src
	root_src="$(findmnt -n -o SOURCE / 2>/dev/null || true)"

	while IFS= read -r name; do
		[[ -n "$name" ]] || continue
		[[ "$name" == loop* || "$name" == ram* || "$name" == fd* || "$name" == sr* ]] && continue
		path="/dev/$name"
		[[ -b "$path" ]] || continue
		type="$(lsblk -dn -o TYPE "$path" 2>/dev/null | head -n1 | tr -d ' ')"
		[[ "$type" == "disk" ]] || continue

		size="$(lsblk -dbn -o SIZE "$path" 2>/dev/null | head -n1 | tr -d ' ')"
		model="$(lsblk -dn -o MODEL "$path" 2>/dev/null | head -n1 | sed 's/[[:space:]]*$//')"
		tran="$(lsblk -dn -o TRAN "$path" 2>/dev/null | head -n1 | tr -d ' ')"
		rota="$(lsblk -dn -o ROTA "$path" 2>/dev/null | head -n1 | tr -d ' ')"

		forbidden=0
		if [[ -n "$SYSTEM_DISK" && "$name" == "$SYSTEM_DISK" ]]; then
			forbidden=1
		fi
		if [[ -n "$root_src" && "$root_src" == *"$name"* ]]; then
			forbidden=1
		fi

		if command -v numfmt >/dev/null 2>&1 && [[ "$size" =~ ^[0-9]+$ ]]; then
			human="$(numfmt --to=iec-i --suffix=B "$size" 2>/dev/null || echo "$size")"
		else
			human="$size"
		fi
		info="$human"
		[[ -n "$model" && "$model" != "-" ]] && info+="  $model"
		[[ -n "$tran" && "$tran" != "-" ]] && info+="  [$tran]"
		if [[ "$rota" == "0" ]]; then
			info+="  SSD/flash"
		elif [[ "$rota" == "1" ]]; then
			info+="  HDD"
		fi
		if [[ "$forbidden" -eq 1 ]]; then
			info+="  ${C_RED}[system — not selectable]${C_RESET}"
		fi

		DRIVE_NAME+=("$name")
		DRIVE_PATH+=("$path")
		DRIVE_INFO+=("$info")
		DRIVE_FORBIDDEN+=("$forbidden")
	done < <(lsblk -dn -o NAME 2>/dev/null)
}

show_drives() {
	local i
	echo
	echo "${C_BOLD}Physical drives${C_RESET}"
	echo "${C_DIM}────────────────────────────────────────────────────────────${C_RESET}"
	if [[ ${#DRIVE_PATH[@]} -eq 0 ]]; then
		warn "No disks found via lsblk."
		return
	fi
	for i in "${!DRIVE_PATH[@]}"; do
		printf "  %2d) %-14s %b\n" "$((i + 1))" "${DRIVE_PATH[$i]}" "${DRIVE_INFO[$i]}"
		# Show children briefly
		lsblk -n -o NAME,SIZE,FSTYPE,MOUNTPOINT "${DRIVE_PATH[$i]}" 2>/dev/null \
			| tail -n +2 | sed 's/^/       /' || true
	done
	echo
}

prompt() {
	# prompt "Label" "default" -> sets REPLY
	local label="$1" def="${2-}"
	if [[ -n "$def" ]]; then
		read -r -p "${label} [${def}]: " REPLY || true
		REPLY="${REPLY:-$def}"
	else
		read -r -p "${label}: " REPLY || true
	fi
}

choose_from_list() {
	# choose_from_list "Title" default_key key:desc ...
	local title="$1" def="$2"
	shift 2
	local items=("$@") k d
	echo
	echo "${C_BOLD}${title}${C_RESET}"
	for item in "${items[@]}"; do
		k="${item%%:*}"
		d="${item#*:}"
		if [[ "$k" == "$def" ]]; then
			printf "  ${C_GREEN}%s${C_RESET}) %s ${C_DIM}(default)${C_RESET}\n" "$k" "$d"
		else
			printf "  %s) %s\n" "$k" "$d"
		fi
	done
	prompt "Choice" "$def"
}

apply_task_defaults() {
	# Set offsets/omit and default wipe BS for the current task family
	case "${TASK:0:1}" in
		s)
			WIPE_BS="${WIPE_BS:-$WIPE_SSD_BS}"
			[[ -z "${OFFSET_SET:-}" ]] && OFFSET="$W_OFFSET"
			[[ -z "${OMIT_SET:-}" ]] && OMIT="$W_OMIT"
			;;
		a|x)
			WIPE_BS="${WIPE_BS:-$WIPE_HDD_BS}"
			[[ -z "${OFFSET_SET:-}" ]] && OFFSET="$W_OFFSET"
			[[ -z "${OMIT_SET:-}" ]] && OMIT="$W_OMIT"
			;;
		v|g)
			WIPE_BS="${WIPE_BS:-$VERIFY_BS}"
			[[ -z "${OFFSET_SET:-}" ]] && OFFSET="$VG_OFFSET"
			[[ -z "${OMIT_SET:-}" ]] && OMIT="$VG_OMIT"
			;;
		*)
			WIPE_BS="${WIPE_BS:-$WIPE_SSD_BS}"
			[[ -z "${OFFSET_SET:-}" ]] && OFFSET="$W_OFFSET"
			[[ -z "${OMIT_SET:-}" ]] && OMIT="$W_OMIT"
			;;
	esac
}

align_4096() {
	local n="$1"
	[[ "$n" =~ ^[0-9]+$ ]] || { echo 0; return; }
	echo $(( (n / 4096) * 4096 ))
}

clamp_bs() {
	local n
	n="$(align_4096 "$1")"
	(( n < 4096 )) && n=4096
	(( n > 1048576 )) && n=1048576
	echo "$n"
}

select_target() {
	local idx
	list_drives
	show_drives
	while true; do
		prompt "Select drive number (or q to quit)" ""
		[[ "$REPLY" == "q" || "$REPLY" == "Q" ]] && exit 0
		[[ "$REPLY" =~ ^[0-9]+$ ]] || { warn "Enter a number."; continue; }
		idx=$((REPLY - 1))
		if (( idx < 0 || idx >= ${#DRIVE_PATH[@]} )); then
			warn "Out of range."
			continue
		fi
		if [[ "${DRIVE_FORBIDDEN[$idx]}" -eq 1 ]]; then
			warn "Cannot wipe the system disk (${DRIVE_PATH[$idx]})."
			continue
		fi
		TARGET="${DRIVE_PATH[$idx]}"
		ok "Selected: $TARGET  ${DRIVE_INFO[$idx]//$'\033'[\[0-9;]*m/}"
		return 0
	done
}

configure_settings() {
	choose_from_list "Task" "$TASK" \
		"s:SSD wipe — firmware SE first, else selective 0x00" \
		"sg:SSD wipe + fast check" \
		"sv:SSD wipe + verify every byte is 0x00" \
		"a:HDD wipe — overwrite every byte with 0x00" \
		"ag:HDD wipe + fast check" \
		"av:HDD wipe + verify" \
		"xv:Paranoid — random + 0x00, then verify" \
		"g:Fast check only (no wipe)" \
		"v:Verify only (no wipe)"
	case "$REPLY" in
		s|sg|sv|a|ag|av|xv|g|v) TASK="$REPLY" ;;
		*) warn "Unknown task, keeping $TASK" ;;
	esac
	OFFSET_SET=; OMIT_SET=
	WIPE_BS=""
	apply_task_defaults

	if [[ "${TASK:0:1}" =~ [sax] ]]; then
		prompt "Wipe block size (n*4096)" "$WIPE_BS"
		WIPE_BS="$(clamp_bs "$REPLY")"
	fi
	if [[ "${TASK:(-1)}" =~ [vg] ]]; then
		prompt "Verify / check block size (n*4096)" "$VERIFY_BS"
		VERIFY_BS="$(clamp_bs "$REPLY")"
	fi
	prompt "Byte offset (n*4096)" "$OFFSET"
	OFFSET="$(align_4096 "$REPLY")"; OFFSET_SET=1
	prompt "Omit bytes at end (n*4096)" "$OMIT"
	OMIT="$(align_4096 "$REPLY")"; OMIT_SET=1
	if [[ "${TASK:(-1)}" == "g" ]]; then
		prompt "Blocks to check (-g)" "$G_BLOCKS"
		G_BLOCKS="$REPLY"
	fi
	prompt "Max bad blocks (-m)" "$MAX_ERRORS"
	MAX_ERRORS="$REPLY"
	prompt "Max retries (-r)" "$MAX_RETRIES"
	MAX_RETRIES="$REPLY"

	if [[ "${TASK:0:1}" =~ [sax] ]]; then
		choose_from_list "Partition table after wipe" "$CREATE" \
			"gpt:Create GPT partition table" \
			"mbr:Create MBR partition table" \
			"none:Do not create partition/table"
		case "$REPLY" in gpt|mbr|none) CREATE="$REPLY" ;; esac

		if [[ "$CREATE" != "none" ]]; then
			choose_from_list "File system" "$FS" \
				"exfat:exFAT" \
				"ntfs:NTFS" \
				"fat32:FAT32" \
				"ext4:ext4" \
				"none:Do not format"
			case "$REPLY" in exfat|ntfs|fat32|ext4|none) FS="$REPLY" ;; esac
			if [[ "$FS" != "none" ]]; then
				prompt "Volume label" "$LABEL"
				LABEL="$REPLY"
				prompt "Log head line" "$HEAD_LINE"
				HEAD_LINE="$REPLY"
			fi
		fi
	else
		CREATE="none"
		FS="none"
	fi
}

show_summary() {
	echo
	echo "${C_BOLD}Summary${C_RESET}"
	echo "${C_DIM}────────────────────────────────────────────────────────────${C_RESET}"
	echo "  Target:     $TARGET"
	echo "  Task:       $TASK"
	echo "  Wipe BS:    ${WIPE_BS:-n/a}"
	echo "  Verify BS:  $VERIFY_BS"
	echo "  Offset:     $OFFSET"
	echo "  Omit:       $OMIT"
	[[ "${TASK:(-1)}" == "g" ]] && echo "  G-blocks:   $G_BLOCKS"
	echo "  Max errors: $MAX_ERRORS"
	echo "  Max retry:  $MAX_RETRIES"
	echo "  Create:     $CREATE"
	echo "  FS:         $FS"
	[[ "$FS" != "none" ]] && echo "  Label:      $LABEL"
	echo "  zd:         $ZD"
	echo "  Log:        $LOG_FILE"
	echo
}

make_log_path() {
	mkdir -p "$LOCAL_PATH"
	local stamp name
	stamp="$(date +%Y-%m-%d_%H%M%S)"
	name="${LOG_NAME_TMPL//%/$stamp}"
	LOG_FILE="${LOCAL_PATH}/${name}"
	# prune old logs
	find "$LOCAL_PATH" -maxdepth 1 -type f -name '*_wiper_log.txt' -mtime +"$KEEP_LOG_DAYS" -delete 2>/dev/null || true
}

log_line() {
	local msg="$*"
	local ts
	ts="$(date '+%Y-%m-%d %H:%M:%S')"
	echo "$msg"
	printf '%s INFO: %s\n' "$ts" "$msg" >>"$LOG_FILE"
}

build_zd_cmd() {
	# build_zd_cmd mode bs  -> fills ZD_CMD array and ZD_CMD_STR
	local mode="$1" bs="$2"
	ZD_CMD=("$ZD")
	case "$mode" in
		a) ZD_CMD+=(-a) ;;
		x) ZD_CMD+=(-x) ;;
		v) ZD_CMD+=(-v) ;;
		g) ZD_CMD+=(-g "$G_BLOCKS") ;;
		s) ;; # default: firmware SE then selective
	esac
	ZD_CMD+=(-b "$bs")
	(( OFFSET > 0 )) && ZD_CMD+=(-o "$OFFSET")
	(( OMIT > 0 )) && ZD_CMD+=(-e "$OMIT")
	ZD_CMD+=(-m "$MAX_ERRORS" -r "$MAX_RETRIES")
	ZD_CMD+=("$TARGET")
	ZD_CMD_STR="${ZD_CMD[*]}"
}

run_zd() {
	local mode="$1" bs="$2"
	build_zd_cmd "$mode" "$bs"
	log_line "Executing: $ZD_CMD_STR"
	set +e
	"${ZD_CMD[@]}" 2>&1 | tee -a "$LOG_FILE"
	local rc=${PIPESTATUS[0]}
	set -e
	return "$rc"
}

# Create partition table + filesystem (Linux equivalent of diskpart)
init_volume() {
	local part="" mkfs_cmd=()
	log_line "Creating partition table ($CREATE) on $TARGET"

	# Ensure no mounted children
	local m
	while IFS= read -r m; do
		[[ -n "$m" ]] || continue
		umount "$m" 2>/dev/null || umount -l "$m" 2>/dev/null || true
	done < <(lsblk -ln -o MOUNTPOINT "$TARGET" 2>/dev/null | awk 'NF')

	wipefs -a "$TARGET" >/dev/null 2>&1 || true

	case "$CREATE" in
		gpt)
			parted -s "$TARGET" mklabel gpt
			parted -s "$TARGET" mkpart primary 1MiB 100%
			;;
		mbr)
			parted -s "$TARGET" mklabel msdos
			parted -s "$TARGET" mkpart primary 1MiB 100%
			;;
		*) return 0 ;;
	esac
	partprobe "$TARGET" 2>/dev/null || true
	sleep 1

	# Resolve first partition name
	if [[ "$TARGET" =~ nvme|mmcblk|loop ]]; then
		part="${TARGET}p1"
	else
		part="${TARGET}1"
	fi
	# Wait for node
	local attempt
	for attempt in $(seq 1 "$ASSIGN_ATTEMPTS"); do
		[[ -b "$part" ]] && break
		# Fallback: first child from lsblk
		part="$(lsblk -ln -o NAME,TYPE "$TARGET" | awk '$2=="part"{print "/dev/"$1; exit}')"
		[[ -b "$part" ]] && break
		sleep 1
	done
	if [[ ! -b "$part" ]]; then
		warn "Partition node not found after create."
		return 1
	fi
	log_line "Partition: $part"

	if [[ "$FS" == "none" ]]; then
		return 0
	fi

	log_line "Formatting $part as $FS (label=$LABEL)"
	case "$FS" in
		exfat)
			if command -v mkfs.exfat >/dev/null 2>&1; then
				mkfs.exfat -n "$LABEL" "$part"
			else
				die "mkfs.exfat not found (install exfatprogs)"
			fi
			;;
		ntfs)
			if command -v mkfs.ntfs >/dev/null 2>&1; then
				mkfs.ntfs -f -L "$LABEL" "$part"
			else
				die "mkfs.ntfs not found (install ntfs-3g)"
			fi
			;;
		fat32)
			if command -v mkfs.vfat >/dev/null 2>&1; then
				mkfs.vfat -F 32 -n "${LABEL:0:11}" "$part"
			else
				die "mkfs.vfat not found (install dosfstools)"
			fi
			;;
		ext4)
			mkfs.ext4 -F -L "$LABEL" "$part"
			;;
		*)
			warn "Unknown FS $FS"
			return 1
			;;
	esac

	# Mount and copy log
	local mnt
	mnt="$(mktemp -d /tmp/wiper-mnt.XXXXXX)"
	if mount "$part" "$mnt"; then
		cp -a "$LOG_FILE" "$mnt/" && ok "Log copied to $part ($(basename "$LOG_FILE"))"
		sync
		umount "$mnt" || umount -l "$mnt" || true
	else
		warn "Could not mount $part to copy log (log remains at $LOG_FILE)"
	fi
	rmdir "$mnt" 2>/dev/null || true
	ASSIGNED_PART="$part"
	return 0
}

run_job() {
	local rc=0 first last
	make_log_path
	{
		echo "$HEAD_LINE"
		echo
		echo "Used software: Wiper Linux TUI v${VERSION}"
		echo "The tool cleans entire physical drives by overwriting data."
		echo "Author: Markus Thilo"
		echo "License: GPL-3"
		echo
	} >"$LOG_FILE"

	log_line "Drive: $TARGET"
	lsblk "$TARGET" 2>/dev/null | tee -a "$LOG_FILE" || true
	echo | tee -a "$LOG_FILE"

	first="${TASK:0:1}"
	last="${TASK:(-1)}"

	if [[ "$first" =~ [sax] ]]; then
		if [[ "$last" =~ [vg] ]]; then
			log_line "A verification pass is pending and will take additional time"
		fi
		run_zd "$first" "$WIPE_BS" || rc=$?
		if (( rc != 0 )); then
			warn "Wipe finished with status $rc"
			log_line "Process was aborted / wipe failed (exit $rc)"
			return "$rc"
		fi
	fi

	if [[ "$last" =~ [vg] ]]; then
		log_line "Verification"
		if [[ "$last" == "g" ]]; then
			run_zd g "$VERIFY_BS" || rc=$?
		else
			run_zd v "$VERIFY_BS" || rc=$?
		fi
		if (( rc != 0 )); then
			warn "Verification failed (exit $rc)"
			log_line "Verification was unsuccessful (exit $rc)"
			return "$rc"
		fi
		log_line "Verification passed"
	fi

	if [[ "$first" =~ [vg] && ${#TASK} -eq 1 ]]; then
		log_line "Process has finished"
		ok "Finished. Log: $LOG_FILE"
		return 0
	fi
	if [[ "$CREATE" == "none" ]]; then
		log_line "Process has finished"
		ok "Finished. Log: $LOG_FILE"
		return 0
	fi

	log_line "Running partition/format (parted/mkfs)"
	if init_volume; then
		log_line "Process has finished"
		ok "Finished. Log: $LOG_FILE"
		[[ -n "${ASSIGNED_PART:-}" ]] && ok "Volume: $ASSIGNED_PART"
	else
		rc=1
		log_line "Process was aborted (partition/format failed)"
		warn "Partition/format failed. Log: $LOG_FILE"
	fi
	return "$rc"
}

confirm_wipe() {
	if [[ "${TASK:0:1}" =~ [vg] && ${#TASK} -eq 1 ]]; then
		return 0
	fi
	echo
	warn "If you continue, all data on"
	echo
	echo "  ${C_BOLD}${C_RED}${TARGET}${C_RESET}"
	echo
	warn "will be erased."
	prompt "Type YES to continue" ""
	[[ "$REPLY" == "YES" ]] || die "Aborted by user."
}

main_menu() {
	while true; do
		clear 2>/dev/null || true
		echo "${C_BOLD}\\  \\ V /  /"
		echo " \\  \\ /  /"
		echo " W I P E R  Linux TUI v${VERSION}$"
		echo " \\ \\   / /"
		echo "  \\ \\ / /"
		echo "   \\ V /${C_RESET}"
		echo "${C_DIM}zd frontend — firmware SE / selective or full 0x00 wipe${C_RESET}"
		echo
		echo "  1) Select drive (lsblk)"
		echo "  2) Configure task / options"
		echo "  3) Show summary"
		echo "  4) Start"
		echo "  q) Quit"
		echo
		[[ -n "$TARGET" ]] && echo "  Current target: ${C_BOLD}$TARGET${C_RESET}  task=$TASK"
		echo
		prompt "Menu" "1"
		case "$REPLY" in
			1) select_target; read -r -p "Press Enter..." _ || true ;;
			2) configure_settings; read -r -p "Press Enter..." _ || true ;;
			3)
				[[ -n "$TARGET" ]] || { warn "No target selected."; read -r -p "Press Enter..." _ || true; continue; }
				show_summary
				read -r -p "Press Enter..." _ || true
				;;
			4)
				[[ -n "$TARGET" ]] || { warn "No target selected."; read -r -p "Press Enter..." _ || true; continue; }
				show_summary
				confirm_wipe
				run_job
				read -r -p "Press Enter..." _ || true
				;;
			q|Q) exit 0 ;;
			*) warn "Unknown choice" ; sleep 1 ;;
		esac
	done
}

usage() {
	cat <<EOF
Usage: sudo $0 [OPTIONS]

Linux TUI for zd with the same workflow as the Windows Wiper GUI:
  list disks (lsblk), choose task, wipe/verify, optional GPT/MBR + filesystem, write log.

Options:
  -h, --help     Show this help
  -t TASK        Task: s|sg|sv|a|ag|av|xv|g|v  (default: $TASK)
  -d DEVICE      Target device (e.g. /dev/sdb) — skips drive menu
  --non-interactive  Run with defaults after -d (still asks YES unless --yes)
  --yes          Do not ask for YES confirmation (dangerous)

EOF
}

NONINT=0
ASSUME_YES=0

parse_args() {
	while [[ $# -gt 0 ]]; do
		case "$1" in
			-h|--help) usage; exit 0 ;;
			-t) TASK="$2"; shift 2 ;;
			-d) TARGET="$2"; shift 2 ;;
			--non-interactive) NONINT=1; shift ;;
			--yes) ASSUME_YES=1; shift ;;
			*) die "Unknown option: $1" ;;
		esac
	done
}

# --- entry ---
parse_args "$@"
need_root
find_zd
command -v lsblk >/dev/null 2>&1 || die "lsblk is required"
detect_system_disk
apply_task_defaults

if [[ "$NONINT" -eq 1 ]]; then
	[[ -n "$TARGET" ]] || die "--non-interactive requires -d DEVICE"
	[[ -b "$TARGET" ]] || die "Not a block device: $TARGET"
	show_summary
	if [[ "$ASSUME_YES" -ne 1 ]]; then
		confirm_wipe
	fi
	run_job
	exit $?
fi

if [[ -n "$TARGET" ]]; then
	[[ -b "$TARGET" ]] || die "Not a block device: $TARGET"
fi

main_menu
