# Wiper

Windows GUI tool written in Python and C to securely wipe drives with an option to treat SSDs gently.

It includes the command line utility zd-win that wipes hard drives by overwriting. Wiper provides a GUI and the option to create a file system and write a log file.

![Wiper screenshot](screenshot.png)

## Installation / Build

If you do not already have Python >= 3.14 and a C compiler, you might download them from https://www.python.org/downloads/ and https://winlibs.com. Python needs some extra libraries that are available using `pip`:
```
python -m pip install pywin32 wmi pyinstaller
```
Clone the repository, e.g.:
```
git clone https://codeberg.org/markusthilo/Wiper.git
```
Change into the `Wiper` folder
```
cd Wiper
```
Cross-compile from Linux (MinGW):
```
./make-exe.sh
```
This builds `zd-win.exe` and the native Win32 `wiper.exe` (from `wiper.c`).

Alternatively on Windows, edit `make.py` so PATH_TO_GCC points to your `gcc`, then:
```
python make.py
```
(that path still packages the Python GUI via PyInstaller into `wiper.exe` + `_internal`).

## Language

By default `labels_en.toml` is used. You can change to `labels_de.toml` in the GUI. You can create your own language/labels file and adopt

```toml
[labels]
English = "labels_en.toml"
Deutsch = "labels_de.toml"
```
in `config.toml`.

GUI layout constants are hardcoded in `wiper.c` / `wiper.py` (formerly `gui.json`). 

## Usage

Launch the executable `wiper.exe`. Administrator privileges are required.

If Python is installed, you can run `python wiper.py` directly within an administrator terminal / PowerShell window.

The following tasks can be combined:

1. Wipe SSD:
   Every block is checked and wiped if bytes not equal to the given value/byte (given in hexadecimal notation, 0 by default) are found. This is intended for solid state drives. This avoids unnecessary write operations. Ideally, the block size is set to the page size of the flash memory (usually 4096 or 80192 bytes).

2. Wipe HDD:
   Every byte is overwritten. A good block size might be 65536. Depending on your system, other values might improve the write speed.

3. Paranoid 3-pass HDD wipe:
   The first pass writes a random block-sized pattern and the second pass writes the given value (0 by default). Every byte is verified in a 3rd pass.

4. Fast check:
   Check a given quantity of blocks to guess if the drive is clean. If an empty drive with partitions/table is checked, offset = 0 and omit = 0 will detect an unclean drive. To tolerate this, spare blocks at the beginning and at the end (for e.g. NTFS) of the drive.

5. Verify:
   This compares every byte with the given value (0 by default). This will only report no errors if the drive after offset and before omit value is completely clean.

When wiping, an additional verification pass is possible.

You can set the value/byte to overwrite with and the block size for writing (and reading). Additionally, you can choose after how many read or write errors a block is considered bad and how many bad blocks are tolerated before aborting the wipe or verify process.

If you choose to create a partition table (GPT or MBR) and a file system (NTFS, exFAT or FAT32), a log file will be written to the new volume (one partition, entire drive, given label).

Geeks might run:
```
zd-win.exe -h
```
This shows what the command line tool can do.

## Legal Notice

### License
Respect GPL-3: https://www.gnu.org/licenses/gpl-3.0.en.html

### Disclaimer
Use the software at your own risk.

This is not a commercial product with an army of developers and a department for quality control behind it.