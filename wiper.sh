#!/usr/bin/env bash
# wiper.sh — Linux TUI for zd (same workflow as the Windows Wiper GUI)
# Author: Markus Thilo <markus.thilo@gmail.com>
# License: MIT
#
# WARNING: Dangerous tool. Designed to erase drives permanently. No undo.
set -euo pipefail

APP_DIR="$(cd "$(dirname "$0")" && pwd)"
VERSION="1.0.0_Beta_2026-12-01"

# --- defaults (match config.toml / Windows GUI) ---
ZD="${APP_DIR}/zd"
LOCAL_PATH="/tmp/wiper"
LOG_NAME_TMPL="%_wiper_log.txt"
KEEP_LOG_DAYS=30
ASSIGN_ATTEMPTS=10
MOUNT_ROOT="/run/media/wiper"

TASK="sv"
WIPE_SSD_BS=4096
WIPE_HDD_BS=4096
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
OFFSET_SET=""
OMIT_SET=""

# --- colors (TTY only) ---
if [[ -t 1 ]]; then
	C_RESET=$'\033[0m'
	C_BOLD=$'\033[1m'
	C_DIM=$'\033[2m'
	C_RED=$'\033[31m'
	C_GREEN=$'\033[32m'
	C_YELLOW=$'\033[33m'
	C_CYAN=$'\033[36m'
	C_REV=$'\033[7m'
else
	C_RESET=""; C_BOLD=""; C_DIM=""; C_RED=""; C_GREEN=""; C_YELLOW=""; C_CYAN=""; C_REV=""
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

banner() {
	echo "${C_BOLD}\\  \\ V /  /"
	echo " \\  \\ /  /"
	echo " W I P E R  Linux TUI v${VERSION}"
	echo " \\ \\   / /"
	echo "  \\ \\ / /"
	echo "   \\ V /${C_RESET}"
	echo "${C_DIM}zd frontend — selective/full 0x00 wipe; -f for firmware SE only${C_RESET}"
	echo
}

restore_tty() {
	stty sane 2>/dev/null || true
	printf '\033[?25h' 2>/dev/null || true
}
trap restore_tty EXIT

# Disk that holds root filesystem (forbidden)
detect_system_disk() {
	local src
	src="$(findmnt -n -o SOURCE / 2>/dev/null || true)"
	[[ -n "$src" ]] || { SYSTEM_DISK=""; return; }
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
		[[ "$name" == loop* || "$name" == zram* || "$name" == ram* || "$name" == fd* || "$name" == sr* ]] && continue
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
			info+="  [system — not selectable]"
		fi

		DRIVE_NAME+=("$name")
		DRIVE_PATH+=("$path")
		DRIVE_INFO+=("$info")
		DRIVE_FORBIDDEN+=("$forbidden")
	done < <(lsblk -dn -o NAME 2>/dev/null)
}

# Always talk to the real terminal (sudo/pipes/leftover stdin).
TTY="${TTY:-/dev/tty}"

flush_tty() {
	local _c
	# Drop any pending keystrokes (e.g. leftover LF after CR from Enter)
	while IFS= read -r -s -n 1 -t 0 _c <"$TTY" 2>/dev/null; do :; done || true
}

# Sets KEY: UP DOWN ENTER QUIT or a single char. Reads from $TTY.
read_key() {
	local k1="" k2="" k3=""
	KEY=""
	IFS= read -r -s -n 1 k1 <"$TTY" || return 1
	if [[ "$k1" == $'\x1b' ]]; then
		IFS= read -r -s -n 1 -t 0.1 k2 <"$TTY" || true
		IFS= read -r -s -n 1 -t 0.1 k3 <"$TTY" || true
		if [[ "$k2" == '[' || "$k2" == 'O' ]]; then
			case "$k3" in
				A) KEY=UP ;;
				B) KEY=DOWN ;;
				*) KEY=OTHER ;;
			esac
		else
			KEY=QUIT	# bare Esc
		fi
	elif [[ "$k1" == $'\n' || "$k1" == $'\r' || -z "$k1" ]]; then
		KEY=ENTER
	elif [[ "$k1" == 'q' || "$k1" == 'Q' ]]; then
		KEY=QUIT
	elif [[ "$k1" == 'k' || "$k1" == 'K' ]]; then
		KEY=UP
	elif [[ "$k1" == 'j' || "$k1" == 'J' ]]; then
		KEY=DOWN
	else
		KEY="$k1"
	fi
	return 0
}

prompt() {
	# prompt "Label" "default" -> sets REPLY (from $TTY)
	local label="$1" def="${2-}"
	printf '\033[?25h' >"$TTY" 2>/dev/null || true
	flush_tty
	if [[ -n "$def" ]]; then
		read -r -p "${label} [${def}]: " REPLY <"$TTY" || true
		REPLY="${REPLY:-$def}"
	else
		read -r -p "${label}: " REPLY <"$TTY" || true
	fi
	flush_tty
}

# Find next selectable index; MENU_SKIP[i]=1 means skip. Uses globals n + MENU_SKIP.
menu_step() {
	local start="$1" dir="$2" j="$1"
	while true; do
		if [[ -z "${MENU_SKIP[$j]:-}" || "${MENU_SKIP[$j]}" == "0" ]]; then
			printf '%s' "$j"
			return 0
		fi
		if [[ "$dir" == up ]]; then
			if (( j <= 0 )); then printf '%s' "$start"; return 0; fi
			j=$((j - 1))
		else
			if (( j >= n - 1 )); then printf '%s' "$start"; return 0; fi
			j=$((j + 1))
		fi
		if (( j == start )); then printf '%s' "$start"; return 0; fi
	done
}

# Arrow-key list picker.
# Usage: menu_pick "Title" default_index "line0" "line1" ...
# Optional: MENU_SKIP[i]=1 marks non-selectable rows (shown dim).
# Optional: MENU_FOOTER_CMD — command name to run after list (e.g. drive preview).
# Sets MENU_IDX on success. q/Esc aborts (exit 0).
menu_pick() {
	local title="$1" cur="$2"
	shift 2
	local items=("$@")
	local i msg=""
	n=${#items[@]}
	[[ $n -gt 0 ]] || die "Nothing to select."
	if (( cur < 0 )); then cur=0; fi
	if (( cur >= n )); then cur=$((n - 1)); fi
	cur="$(menu_step "$cur" down)"

	flush_tty
	printf '\033[?25l' >"$TTY" 2>/dev/null || true
	while true; do
		clear 2>/dev/null || true
		banner
		echo "${C_BOLD}${title}${C_RESET}"
		echo "${C_DIM}────────────────────────────────────────────────────────────${C_RESET}"
		for i in "${!items[@]}"; do
			if [[ -n "${MENU_SKIP[$i]:-}" && "${MENU_SKIP[$i]}" == "1" ]]; then
				if (( i == cur )); then
					printf "  ${C_REV}${C_DIM}> %s${C_RESET}\n" "${items[$i]}"
				else
					printf "  ${C_DIM}  %s${C_RESET}\n" "${items[$i]}"
				fi
			elif (( i == cur )); then
				printf "  ${C_REV}${C_BOLD}> %s${C_RESET}\n" "${items[$i]}"
			else
				printf "    %s\n" "${items[$i]}"
			fi
		done
		if [[ -n "${MENU_FOOTER_CMD:-}" ]]; then
			echo
			"$MENU_FOOTER_CMD" "$cur" || true
		fi
		echo
		echo "${C_DIM}↑/↓ or j/k  move    Enter  select    q  quit${C_RESET}"
		if [[ -n "$msg" ]]; then
			echo "${C_YELLOW}$msg${C_RESET}"
			msg=""
		fi

		if ! read_key; then
			die "Lost terminal input."
		fi
		case "$KEY" in
			UP)
				if (( cur > 0 )); then cur="$(menu_step $((cur - 1)) up)"; fi
				;;
			DOWN)
				if (( cur < n - 1 )); then cur="$(menu_step $((cur + 1)) down)"; fi
				;;
			QUIT)
				restore_tty
				echo
				exit 0
				;;
			ENTER)
				if [[ -n "${MENU_SKIP[$cur]:-}" && "${MENU_SKIP[$cur]}" == "1" ]]; then
					msg="That entry is not selectable."
					continue
				fi
				MENU_IDX=$cur
				flush_tty
				printf '\033[?25h' >"$TTY" 2>/dev/null || true
				return 0
				;;
		esac
	done
}

# menu_pick_keys "Title" default_key "key:description" ...
# Sets REPLY to the chosen key.
menu_pick_keys() {
	local title="$1" def="$2"
	shift 2
	local items=("$@")
	local keys=() labels=() i def_idx=0
	MENU_SKIP=()
	MENU_FOOTER_CMD=""
	for i in "${!items[@]}"; do
		keys+=("${items[$i]%%:*}")
		labels+=("${items[$i]#*:}")
		if [[ "${keys[$i]}" == "$def" ]]; then def_idx=$i; fi
	done
	menu_pick "$title" "$def_idx" "${labels[@]}"
	REPLY="${keys[$MENU_IDX]}"
}

apply_task_defaults() {
	case "${TASK:0:1}" in
		s|f)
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
	(( n > 16777216 )) && n=16777216	# 16 MiB, match zd MAX_BS
	echo "$n"
}

drive_preview() {
	local c="$1"
	echo "${C_BOLD}Partitions on ${DRIVE_PATH[$c]}${C_RESET}"
	lsblk -o NAME,SIZE,FSTYPE,LABEL,MOUNTPOINT "${DRIVE_PATH[$c]}" 2>/dev/null | sed 's/^/  /' || true
}

select_target() {
	local i def=-1 lines=()

	list_drives
	[[ ${#DRIVE_PATH[@]} -gt 0 ]] || die "No disks found via lsblk."

	MENU_SKIP=()
	for i in "${!DRIVE_PATH[@]}"; do
		lines+=("$(printf '%-14s %s' "${DRIVE_PATH[$i]}" "${DRIVE_INFO[$i]}")")
		MENU_SKIP[$i]="${DRIVE_FORBIDDEN[$i]}"
		if [[ "${DRIVE_FORBIDDEN[$i]}" == "0" && "$def" -lt 0 ]]; then
			def=$i
		fi
	done
	(( def >= 0 )) || die "No selectable (non-system) disks found."

	MENU_FOOTER_CMD=drive_preview
	menu_pick "Select target drive" "$def" "${lines[@]}"
	MENU_FOOTER_CMD=""
	TARGET="${DRIVE_PATH[$MENU_IDX]}"
}

configure_settings() {
	clear 2>/dev/null || true
	menu_pick_keys "Select task" "$TASK" \
		"s:SSD wipe — selective 0x00 on non-empty pages" \
		"sg:SSD wipe + fast check" \
		"sv:SSD wipe + verify every byte is 0x00" \
		"f:Firmware SE / sanitize only (-f); error if unavailable" \
		"fg:Firmware SE (-f) + fast check" \
		"fv:Firmware SE (-f) + verify every byte is 0x00" \
		"a:HDD wipe — overwrite every byte with 0x00" \
		"ag:HDD wipe + fast check" \
		"av:HDD wipe + verify" \
		"xv:Paranoid — random + 0x00, then verify" \
		"g:Fast check only (no wipe)" \
		"v:Verify only (no wipe)"
	TASK="$REPLY"
	OFFSET_SET=; OMIT_SET=
	WIPE_BS=""
	apply_task_defaults

	clear 2>/dev/null || true
	banner
	echo "${C_BOLD}Options${C_RESET}  ${C_DIM}(target $TARGET  task $TASK)${C_RESET}"
	echo "${C_DIM}────────────────────────────────────────────────────────────${C_RESET}"
	echo

	if [[ "${TASK:0:1}" =~ [saxf] ]]; then
		prompt "Wipe block size (n*4096)" "$WIPE_BS"
		WIPE_BS="$(clamp_bs "$REPLY")"
	fi
	if [[ "$(task_last "$TASK")" =~ [vg] ]]; then
		prompt "Verify / check block size (n*4096)" "$VERIFY_BS"
		VERIFY_BS="$(clamp_bs "$REPLY")"
	fi
	prompt "Byte offset (n*4096)" "$OFFSET"
	OFFSET="$(align_4096 "$REPLY")"; OFFSET_SET=1
	prompt "Omit bytes at end (n*4096)" "$OMIT"
	OMIT="$(align_4096 "$REPLY")"; OMIT_SET=1
	if [[ "$(task_last "$TASK")" == "g" ]]; then
		prompt "Blocks to check (-g)" "$G_BLOCKS"
		G_BLOCKS="$REPLY"
	fi
	prompt "Max bad blocks (-m)" "$MAX_ERRORS"
	MAX_ERRORS="$REPLY"
	prompt "Max retries (-r)" "$MAX_RETRIES"
	MAX_RETRIES="$REPLY"

	if [[ "${TASK:0:1}" =~ [saxf] ]]; then
		menu_pick_keys "Partition table after wipe" "$CREATE" \
			"gpt:Create GPT partition table" \
			"mbr:Create MBR partition table" \
			"none:Do not create partition/table"
		CREATE="$REPLY"

		if [[ "$CREATE" != "none" ]]; then
			menu_pick_keys "File system" "$FS" \
				"exfat:exFAT" \
				"ntfs:NTFS" \
				"fat32:FAT32" \
				"ext4:ext4" \
				"none:Do not format"
			FS="$REPLY"
			if [[ "$FS" != "none" ]]; then
				clear 2>/dev/null || true
				banner
				echo "${C_BOLD}Volume label / log head${C_RESET}"
				echo "${C_DIM}────────────────────────────────────────────────────────────${C_RESET}"
				echo
				prompt "Volume label" "$LABEL"
				LABEL="$REPLY"
				prompt "Log head line" "$HEAD_LINE"
				HEAD_LINE="$REPLY"
			fi
		else
			FS="none"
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
	[[ "$(task_last "$TASK")" == "g" ]] && echo "  G-blocks:   $G_BLOCKS"
	echo "  Max errors: $MAX_ERRORS"
	echo "  Max retry:  $MAX_RETRIES"
	echo "  Create:     $CREATE"
	echo "  FS:         $FS"
	[[ "$FS" != "none" ]] && echo "  Label:      $LABEL"
	echo "  zd:         $ZD"
	[[ -n "$LOG_FILE" ]] && echo "  Log:        $LOG_FILE"
	echo
}

make_log_path() {
	mkdir -p "$LOCAL_PATH"
	local stamp name
	stamp="$(date +%Y-%m-%d_%H%M%S)"
	name="${LOG_NAME_TMPL//%/$stamp}"
	LOG_FILE="${LOCAL_PATH}/${name}"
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
	local mode="$1" bs="$2"
	ZD_CMD=("$ZD")
	case "$mode" in
		a) ZD_CMD+=(-a) ;;
		x) ZD_CMD+=(-x) ;;
		f) ZD_CMD+=(-f) ;;
		v) ZD_CMD+=(-v) ;;
		g) ZD_CMD+=(-g "$G_BLOCKS") ;;
		s) ;; # selective 0x00 (zd default)
	esac
	ZD_CMD+=(-b "$bs")
	(( OFFSET > 0 )) && ZD_CMD+=(-o "$OFFSET")
	(( OMIT > 0 )) && ZD_CMD+=(-e "$OMIT")
	ZD_CMD+=(-m "$MAX_ERRORS" -r "$MAX_RETRIES")
	ZD_CMD+=("$TARGET")
	ZD_CMD_STR="${ZD_CMD[*]}"
}

# Append zd stdout to the log, omitting CR progress lines ("... n% ... ETA ...")
zd_log_filter() {
	# Turn \r progress updates into lines, drop spinner/ETA noise, keep real messages
	tr '\r' '\n' | grep -Ev '^\.\.\. [0-9]+%,' >>"$LOG_FILE" || true
}

run_zd() {
	local mode="$1" bs="$2" rc
	build_zd_cmd "$mode" "$bs"
	log_line "Executing: $ZD_CMD_STR"
	set +e
	# Full stream to stdout (live \r progress); filtered copy to log
	"${ZD_CMD[@]}" 2>&1 | tee >(zd_log_filter)
	rc=${PIPESTATUS[0]}
	set -e
	return "$rc"
}

# Map filesystem → parted type name / GPT flag / MBR id for logging
part_type_for_fs() {
	# sets PART_PARTED_FS (arg to mkpart), PART_GPT_FLAG (optional parted set), PART_MBR_ID, PART_TYPE_DESC
	PART_PARTED_FS=""
	PART_GPT_FLAG=""
	PART_MBR_ID=""
	PART_TYPE_DESC=""
	case "$FS" in
		ext4)
			PART_PARTED_FS="ext4"
			PART_MBR_ID="0x83"
			PART_TYPE_DESC="Linux filesystem (GPT type linux / MBR 0x83)"
			;;
		ntfs)
			PART_PARTED_FS="ntfs"
			PART_GPT_FLAG="msftdata"
			PART_MBR_ID="0x07"
			PART_TYPE_DESC="Microsoft basic data / NTFS (GPT msftdata / MBR 0x07)"
			;;
		exfat)
			PART_PARTED_FS="ntfs"	# type code same family; format with mkfs.exfat
			PART_GPT_FLAG="msftdata"
			PART_MBR_ID="0x07"
			PART_TYPE_DESC="Microsoft basic data / exFAT (GPT msftdata / MBR 0x07)"
			;;
		fat32)
			PART_PARTED_FS="fat32"
			PART_GPT_FLAG="msftdata"
			PART_MBR_ID="0x0c"
			PART_TYPE_DESC="FAT32 LBA (GPT msftdata / MBR 0x0c)"
			;;
		none|*)
			PART_PARTED_FS=""
			PART_MBR_ID="0x83"
			PART_TYPE_DESC="Unspecified / Linux (MBR 0x83)"
			;;
	esac
}

sanitize_mount_name() {
	local s="$1"
	s="${s//\//_}"
	s="${s// /_}"
	s="$(printf '%s' "$s" | tr -cd 'A-Za-z0-9._+-')"
	[[ -n "$s" ]] || s="Volume"
	printf '%s' "$s"
}

# Last character of TASK (avoid ${var:(-1)} which some shells misparse)
task_last() {
	local t="$1"
	[[ -n "$t" ]] || { printf ''; return; }
	printf '%s' "${t: -1}"
}

# Unmount every filesystem on the target disk (and its partitions) before wipe/format
unmount_target() {
	local m sorted=""
	# Collect mountpoints (lsblk lists the disk + children); deepest paths first
	while IFS= read -r m; do
		[[ -n "$m" && "$m" == /* ]] || continue
		sorted+="$m"$'\n'
	done < <(lsblk -ln -o MOUNTPOINT "$TARGET" 2>/dev/null | awk 'NF && $0 ~ /^\//')

	if [[ -z "$sorted" ]]; then
		return 0
	fi

	log_line "Unmounting volumes on $TARGET before wipe"
	while IFS= read -r m; do
		[[ -n "$m" ]] || continue
		if mountpoint -q "$m" 2>/dev/null || findmnt -n "$m" >/dev/null 2>&1; then
			info "Unmounting $m"
			if umount "$m" 2>/dev/null || umount -l "$m" 2>/dev/null; then
				log_line "Unmounted $m"
			else
				warn "Could not unmount $m"
				log_line "Warning: could not unmount $m"
			fi
		fi
	done < <(printf '%s' "$sorted" | awk '{ print length, $0 }' | sort -nr | cut -d' ' -f2-)
}

wait_for_part() {
	local guess="$1" attempt part
	for attempt in $(seq 1 "$ASSIGN_ATTEMPTS"); do
		if [[ -b "$guess" ]]; then
			printf '%s' "$guess"
			return 0
		fi
		part="$(lsblk -ln -o NAME,TYPE "$TARGET" 2>/dev/null | awk '$2=="part"{print "/dev/"$1; exit}')"
		if [[ -n "$part" && -b "$part" ]]; then
			printf '%s' "$part"
			return 0
		fi
		sleep 1
		partprobe "$TARGET" 2>/dev/null || true
	done
	return 1
}

# Map wizard FS name → mount(8) / blkid type
mount_fstype() {
	case "$1" in
		exfat) printf '%s' "exfat" ;;
		ntfs)  printf '%s' "ntfs" ;;
		fat32) printf '%s' "vfat" ;;
		ext4)  printf '%s' "ext4" ;;
		*)     printf '%s' "$1" ;;
	esac
}

# Load FS driver if needed, settle after mkfs, then mount with explicit -t
mount_partition() {
	local part="$1" mnt="$2" want="$3"
	local mtype detected attempt helper

	mtype="$(mount_fstype "$want")"
	case "$mtype" in
		exfat) modprobe exfat 2>/dev/null || true ;;
		ntfs)  modprobe fuse 2>/dev/null || true; modprobe ntfs3 2>/dev/null || true ;;
		vfat)  modprobe vfat 2>/dev/null || true ;;
		ext4)  modprobe ext4 2>/dev/null || true ;;
	esac

	sync
	blockdev --flushbufs "$part" 2>/dev/null || true
	udevadm settle --timeout=10 2>/dev/null || sleep 1

	for attempt in 1 2 3 4 5; do
		detected="$(blkid -p -o value -s TYPE "$part" 2>/dev/null || true)"
		[[ -n "$detected" ]] || detected="$mtype"

		if mount -t "$detected" "$part" "$mnt" 2>/dev/null; then
			return 0
		fi
		if [[ "$detected" != "$mtype" ]] && mount -t "$mtype" "$part" "$mnt" 2>/dev/null; then
			return 0
		fi

		# Fuse / helper fallbacks (exFAT / NTFS)
		if [[ "$mtype" == "exfat" ]]; then
			for helper in mount.exfat-fuse mount.exfat exfat-fuse; do
				if command -v "$helper" >/dev/null 2>&1; then
					"$helper" "$part" "$mnt" 2>/dev/null && return 0
				fi
			done
		fi
		if [[ "$mtype" == "ntfs" ]] && command -v ntfs-3g >/dev/null 2>&1; then
			ntfs-3g "$part" "$mnt" 2>/dev/null && return 0
		fi

		sleep 1
		partprobe "$TARGET" 2>/dev/null || true
		udevadm settle 2>/dev/null || true
	done

	# Last resort: let mount(8) autodetect (may still fail without module)
	mount "$part" "$mnt"
}

# Create partition table → max-size partition → type id → filesystem → mount under /run/media/wiper
init_volume() {
	local part="" mnt="" safe_label="" m guess
	[[ "$CREATE" == "none" ]] && return 0

	command -v parted >/dev/null 2>&1 || die "parted is required to create a partition table"

	log_line "Creating partition table ($CREATE) on $TARGET"
	part_type_for_fs
	log_line "Partition type: $PART_TYPE_DESC (filesystem=$FS)"

	unmount_target

	wipefs -a "$TARGET" >/dev/null 2>&1 || true

	case "$CREATE" in
		gpt)
			parted -s -a optimal "$TARGET" mklabel gpt
			# Maximum-size partition starting at 1 MiB
			if [[ -n "$PART_PARTED_FS" ]]; then
				parted -s -a optimal "$TARGET" mkpart "$LABEL" "$PART_PARTED_FS" 1MiB 100%
			else
				parted -s -a optimal "$TARGET" mkpart "$LABEL" 1MiB 100%
			fi
			# GPT: ensure Microsoft Basic Data when needed (exFAT/NTFS/FAT)
			if [[ -n "$PART_GPT_FLAG" ]]; then
				parted -s "$TARGET" set 1 "$PART_GPT_FLAG" on 2>/dev/null || true
			fi
			# Prefer sgdisk type codes when available (more explicit GUID)
			if command -v sgdisk >/dev/null 2>&1; then
				case "$FS" in
					ext4|none) sgdisk -t 1:8300 "$TARGET" >/dev/null ;;
					ntfs|exfat|fat32) sgdisk -t 1:0700 "$TARGET" >/dev/null ;;
				esac
			fi
			;;
		mbr)
			parted -s -a optimal "$TARGET" mklabel msdos
			if [[ -n "$PART_PARTED_FS" ]]; then
				parted -s -a optimal "$TARGET" mkpart primary "$PART_PARTED_FS" 1MiB 100%
			else
				parted -s -a optimal "$TARGET" mkpart primary 1MiB 100%
			fi
			# Explicit MBR type id
			if command -v sfdisk >/dev/null 2>&1 && [[ -n "$PART_MBR_ID" ]]; then
				sfdisk --part-type "$TARGET" 1 "${PART_MBR_ID#0x}" >/dev/null 2>&1 \
					|| sfdisk --part-type "$TARGET" 1 "$PART_MBR_ID" >/dev/null 2>&1 \
					|| true
			fi
			;;
		*)
			return 0
			;;
	esac

	partprobe "$TARGET" 2>/dev/null || true
	udevadm settle 2>/dev/null || sleep 1

	if [[ "$TARGET" =~ nvme|mmcblk|loop ]]; then
		guess="${TARGET}p1"
	else
		guess="${TARGET}1"
	fi
	if ! part="$(wait_for_part "$guess")"; then
		warn "Partition node not found after create."
		return 1
	fi
	log_line "Partition: $part (table=$CREATE, type=$PART_TYPE_DESC)"

	if [[ "$FS" != "none" ]]; then
		log_line "Formatting $part as $FS (label=$LABEL)"
		case "$FS" in
			exfat)
				command -v mkfs.exfat >/dev/null 2>&1 || die "mkfs.exfat not found (install exfatprogs)"
				mkfs.exfat -n "$LABEL" "$part"
				;;
			ntfs)
				command -v mkfs.ntfs >/dev/null 2>&1 || die "mkfs.ntfs not found (install ntfs-3g)"
				mkfs.ntfs -f -L "$LABEL" "$part"
				;;
			fat32)
				command -v mkfs.vfat >/dev/null 2>&1 || die "mkfs.vfat not found (install dosfstools)"
				mkfs.vfat -F 32 -n "${LABEL:0:11}" "$part"
				;;
			ext4)
				mkfs.ext4 -F -L "$LABEL" "$part"
				;;
			*)
				warn "Unknown FS $FS"
				return 1
				;;
		esac
		# Let the kernel / udev see the new superblock before mount
		sync
		blockdev --flushbufs "$part" 2>/dev/null || true
		udevadm settle --timeout=10 2>/dev/null || sleep 1
	fi

	# Mount under /run/media/wiper/<label> and copy the log
	safe_label="$(sanitize_mount_name "$LABEL")"
	mnt="${MOUNT_ROOT}/${safe_label}"
	mkdir -p "$mnt"
	# If something is already mounted here, unmount first
	if mountpoint -q "$mnt" 2>/dev/null; then
		umount "$mnt" 2>/dev/null || umount -l "$mnt" 2>/dev/null || true
	fi
	if [[ "$FS" == "none" ]]; then
		log_line "No filesystem requested; skipping mount (log remains at $LOG_FILE)"
		ASSIGNED_PART="$part"
		ASSIGNED_MNT=""
		return 0
	fi
	if mount_partition "$part" "$mnt" "$FS"; then
		cp -a "$LOG_FILE" "$mnt/" && ok "Log copied to $mnt/$(basename "$LOG_FILE")"
		sync
		log_line "Mounted $part at $mnt (fs=$FS)"
		ASSIGNED_MNT="$mnt"
	else
		warn "Could not mount $part at $mnt (log remains at $LOG_FILE)"
		ASSIGNED_MNT=""
	fi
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
		echo "WARNING: This tool erases data permanently"
		echo "Author: Markus Thilo"
		echo "License: MIT"
		echo "See DISCLAIMER distributed with Wiper."
		echo
	} >"$LOG_FILE"

	log_line "Drive: $TARGET"
	lsblk "$TARGET" 2>/dev/null | tee -a "$LOG_FILE" || true
	echo | tee -a "$LOG_FILE"

	# Ensure no partition of the target is still mounted when wiping starts
	unmount_target

	first="${TASK:0:1}"
	last="$(task_last "$TASK")"

	if [[ "$first" =~ [saxf] ]]; then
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
		ok "Finished. Working log: $LOG_FILE"
		[[ -n "${ASSIGNED_PART:-}" ]] && ok "Volume: $ASSIGNED_PART"
		[[ -n "${ASSIGNED_MNT:-}" ]] && ok "Mounted: $ASSIGNED_MNT"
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
	warn "DANGER: This tool erases data permanently. There is no undo."
	echo "If you continue, all data on ${C_BOLD}${C_RED}${TARGET}${C_RESET} will be erased."
	prompt "Type YES to continue (capital letters!)" ""
	[[ "$REPLY" == "YES" ]] || die "Aborted by user."
}

# Linear wizard: drive → task → options → summary → confirm → wipe/verify
run_wizard() {
	if [[ -z "$TARGET" ]]; then
		select_target
	else
		[[ -b "$TARGET" ]] || die "Not a block device: $TARGET"
	fi
	flush_tty
	ok "Selected: $TARGET"

	# Step 2+: task, numeric options, partition/FS (arrow lists + prompts)
	configure_settings
	flush_tty

	clear 2>/dev/null || true
	banner
	show_summary
	confirm_wipe
	flush_tty
	run_job
}

usage() {
	cat <<EOF
Usage: sudo $0 [OPTIONS]

Linux TUI for zd with the same workflow as the Windows Wiper GUI.
Interactive mode is a step-by-step wizard (arrow keys to select):
  drives (lsblk) → task → options → partition/FS → confirm → wipe.

WARNING: This is obviously a dangerous tool as it purposes is to erase data permanently.
         Read DISCLAIMER before use.

Options:
  -h, --help     Show this help
  -t TASK        Task: s|sg|sv|f|fg|fv|a|ag|av|xv|g|v  (default: $TASK)
  -d DEVICE      Target device (e.g. /dev/sdb) — skips drive step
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

if [[ ! -t 0 || ! -t 1 ]]; then
	die "Interactive mode needs a TTY (or use -d DEVICE --non-interactive)."
fi

run_wizard
exit $?
