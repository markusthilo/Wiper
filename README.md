# Wiper

Windows and Linux tool written in C to securely wipe drives with an option to treat SSDs gently.

**WARNING: This is a dangerous tool.** It is designed to erase entire physical drives (firmware secure erase / sanitize and/or overwrite with 0x00). **There is no undo.** Selecting the wrong device destroys that data permanently. Read [DISCLAIMER](DISCLAIMER) and [LICENSE](LICENSE) before use.

It includes the command line utility `zd` / `zd-win` that wipes hard drives by overwriting. On Windows, Wiper provides a Win32 GUI and the option to create a file system and write a log file. On Linux, `wiper` (`wiper.sh`) is a TUI front-end for the same workflow.

![Wiper screenshot](screenshot.png)

## Installation / Build

You need a C compiler. For Windows builds from Linux, use MinGW-w64 (e.g. from https://winlibs.com or your distro packages).

Clone the repository, e.g.:
```
git clone https://codeberg.org/markusthilo/Wiper.git
```
Change into the `Wiper` folder
```
cd Wiper
```

### Windows (portable)

Cross-compile from Linux (MinGW):
```
./make-exe.sh
```
This builds `zd-win.exe` and the native Win32 `wiper.exe` (from `wiper.c`).

Build a portable release zip:
```
./make-zip.sh
```

### Linux (from source)

```
./make-bin.sh
sudo ./install-linux.sh
```
Or run without installing:
```
./make-bin.sh
sudo ./wiper.sh
```

`PREFIX` and `DESTDIR` work as usual (`PREFIX=/usr/local sudo ./install-linux.sh`). Windows executables are not installed. After install: `man wiper`, `man zd`, docs in `/usr/share/wiper` (including `DISCLAIMER`).

### Debian `.deb`

```
./make-bin.sh --deb
sudo dpkg -i dist/wiper_*.deb
```
`./packaging/debian/make-deb.sh` does the same (`--skip-build` reuses an existing `zd`).

### Arch AUR

`packaging/arch/PKGBUILD` is a `wiper-git` package (`makepkg -si` from that directory after the PKGBUILD is on the AUR).

Prepare or publish with:
```
./packaging/arch/push-aur.sh --dry-run
./packaging/arch/push-aur.sh
```
Needs an AUR account and SSH access to `aur.archlinux.org`.

## Language

By default `labels_en.toml` is used. You can change to `labels_de.toml` in the GUI. You can create your own language/labels file and adopt

```toml
[labels]
English = "labels_en.toml"
Deutsch = "labels_de.toml"
```
in `config.toml`.

GUI layout constants are hardcoded in `wiper.c`.

## Usage

### Windows

Launch the executable `wiper.exe`. Administrator privileges are required.

### Linux

```
sudo wiper
```
or from the source tree:
```
sudo ./wiper.sh
```

The following tasks can be combined:

1. Wipe SSD (selective):
   Every block is checked and wiped if bytes not equal to 0x00 are found. This is intended for solid state drives. This avoids unnecessary write operations. Ideally, the block size is set to the page size of the flash memory (usually 4096 or 8192 bytes).

2. Firmware secure erase (`-f` / tasks `f`, `fg`, `fv`):
   Try drive firmware secure erase / sanitize only. If it is unavailable or fails, the tool exits with an error (no overwrite fallback). Whole disk only (offset/omit must be 0). Prefer this when the drive supports it — usually much faster than host overwrite.

3. Wipe HDD / full overwrite (`-a`):
   Every byte is overwritten with 0x00. Default block size is 4096; for speed try `-b 65536` up to `-b 1048576` (max 16 MiB). `zd` batches writes (~1 MiB) and uses sequential I/O hints / end flush.

4. Paranoid 3-pass HDD wipe:
   The first pass writes a random block-sized pattern and the second pass writes 0x00. Every byte is verified in a 3rd pass.

5. Fast check:
   Check a given quantity of blocks to guess if the drive is clean. If an empty drive with partitions/table is checked, offset = 0 and omit = 0 will detect an unclean drive. To tolerate this, spare blocks at the beginning and at the end (for e.g. NTFS) of the drive.

6. Verify:
   This compares every byte with 0x00. This will only report no errors if the drive after offset and before omit value is completely clean.

When wiping, an additional verification pass is possible.

You can set the block size for writing (and reading). Additionally, you can choose after how many read or write errors a block is considered bad and how many bad blocks are tolerated before aborting the wipe or verify process.

If you choose to create a partition table (GPT or MBR) and a file system (NTFS, exFAT or FAT32), a log file will be written to the new volume (one partition, entire drive, given label).

Geeks might run:
```
zd-win.exe -h
```
or on Linux:
```
zd -h
```
This shows what the command line tool can do.

## Legal Notice

MIT. See [LICENSE](LICENSE). The short notice in help text is the brief form. The full US and EU text is [DISCLAIMER](DISCLAIMER).

Markus Thilo \<markus.thilo@proton.me\>  
https://codeberg.org/markusthilo/Wiper
