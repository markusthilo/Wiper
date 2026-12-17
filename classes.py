#!/usr/bin/env python3
# -*- coding: utf-8 -*-

import logging
from json import load, dump
from tomllib import load as load_toml
from pathlib import Path
from time import strftime, time
from sys import exc_info
from traceback import format_exc
from subprocess import Popen, PIPE, STARTUPINFO, STARTF_USESHOWWINDOW
from wmi import WMI

class Config:
	'''Load configuration file in TOML format'''

	def __init__(self, app_dir_path):
		'''Read config file'''
		with app_dir_path.joinpath('config.toml').open('rb') as fp:
			for key, value in load_toml(fp).items():
				if key.endswith('_path'):
					if value.startswith('$HOME/') or value.startswith('$HOME\\'):
						self.__dict__[key] = Path().home().joinpath(value[6:]).resolve()
					elif value.startswith('$APP/') or value.startswith('$APP\\'):
						self.__dict__[key] = app_dir_path.joinpath(value[5:]).resolve()
					else:
						self.__dict__[key] = Path(value).resolve()
				else:
					self.__dict__[key] = value

class Settings:
	'''Handle user settings'''

	def __init__(self, config):
		'''Generate object for setting, try to load from JSON file'''
		self.path = config.local_path / config.settings_name
		self._keys = (
			'lang',
			'task',
			'wipe_ssd_bs',
			'wipe_hdd_bs',
			'verify_bs',
			'value',
			'w_offset',
			'w_omit',
			'vg_offset',
			'vg_omit',
			'g_blocks',
			'max_errors',
			'max_retries',
			'create',
			'fs',
			'label',
			'head_line'
		)
		try:
			with self.path.open(encoding='utf-8') as fp:
				items = load(fp)
		except:
			items = dict()
			config.local_path.mkdir(parents=True, exist_ok=True)
		for key in self._keys:
			self.__dict__[key] = items[key] if key in items else config.__dict__[f'default_{key}']

	def save(self):
		'''Save settings file'''
		with self.path.open('w', encoding='utf-8') as fp:
			dump({key: self.__dict__[key] for key in self._keys}, fp)

class Toml:
	'''Read TOML file (labels etc.)'''

	def __init__(self, path):
		'''Read labels file'''
		with path.open('rb') as fp:
			for key, value in load_toml(fp).items():
				self.__dict__[key] = value


# Backward-compatible alias
Json = Toml

class Logger:
	'''Handle logging'''

	@staticmethod
	def translate_level(level):
		'''Translate logging level from string to value'''
		try:
			return logging.__dict__[level.upper()]
		except:
			return logging.DEBUG

	@staticmethod
	def debug(message):
		'''Log debug message'''
		logging.debug(message)
		return message

	@staticmethod
	def info(message):
		'''Log info message'''
		logging.info(message)
		return message

	@staticmethod
	def exception(level, message=None):
		'''Log exception'''
		msg_parts = list()
		if message:
			msg_parts.append(f'{message}')
		ex_type, ex_text, traceback = exc_info()
		if ex_type:
			msg_parts.append(f'{ex_type.__name__}: {ex_text}')
		if traceback:
			msg_parts.append(f'{format_exc().strip()}')
		logging.__dict__[level.lower()](', '.join(msg_parts))

	@staticmethod
	def warning(message=None):
		'''Log warning'''
		Logger.exception('warning', message=message)
		return message

	@staticmethod
	def error(message=None):
		'''Log error'''
		Logger.exception('error', message=message)
		return message

	@staticmethod
	def critical(message=None):
		'''Log critical error'''
		Logger.exception('critical', message=message)
		return message

	def __init__(self, config, head=None, echo=None):
		'''Generate object for logging'''
		self.path = config.local_path / config.log_name.replace('%', strftime('%Y-%m-%d_%H%M%S'))
		self.level = self.translate_level(config.log_level)
		keep = 864000 * config.keep_log	# days in seconds
		now = int(time())
		for path in self.path.parent.glob(f'*{config.log_name.replace("%", "*")}'):
			self.debug(f'Found old log file {path}')
			if now - path.stat().st_mtime > keep:
				try:
					path.unlink()
				except:
					self.warning(f'Unable to delete expired log file {path}')
		self._logger = logging.getLogger()
		self._logger.setLevel(self.level)
		self._filehandler = logging.FileHandler(filename=self.path, mode='w', encoding='utf-8')
		self._filehandler.setFormatter(logging.Formatter('%(asctime)s %(levelname)s: %(message)s', datefmt='%Y-%m-%d %H:%M:%S'))
		self._logger.addHandler(self._filehandler)
		self.debug(f'Start logging to {self.path} at level {config.log_level}')
		if head:
			self.info(head)
		if echo:
			class echo_stream:	# stream handler using echo
				@staticmethod
				def write(message):
					try:
						echo(message.strip())
					except:
						pass
			self._streamhandler = logging.StreamHandler(stream=echo_stream)
		else:
			self._streamhandler = logging.StreamHandler()
		self._streamhandler.setFormatter(logging.Formatter('%(levelname)s: %(message)s'))
		self._logger.addHandler(self._streamhandler)

	def close(self):
		'''Delete log file handler'''
		self.debug('Closing log file and stream')
		self._logger.removeHandler(self._filehandler)
		self._filehandler.close()
		self._logger.removeHandler(self._streamhandler)
		self._streamhandler.close()

class Size(int):
	'''Human readable size'''

	def __repr__(self):
		'''Generate readable size'''
		def _round(*base):	# internal function to calculate human readable
			for prefix, b in base:
				rnd = round(self/b, 2)
				if rnd >= 1:
					break
			if rnd >= 10:
				rnd = round(rnd, 1)
			if rnd >= 100:
				rnd = round(rnd)
			return f'{rnd} {prefix}', rnd
		if self < 0:
			raise ValueError('Size must be positive')
		iec, rnd_iec = _round(('PiB', 2**50), ('TiB', 2**40), ('GiB', 2**30), ('MiB', 2**20), ('kiB', 2**10))
		si, rnd_si = _round(('PB', 10**15), ('TB', 10**12), ('GB', 10**9), ('MB', 10**6), ('kB', 10**3))
		return (f'{iec} / {si}') if rnd_iec or rnd_si else f'{int(self)} B'

	def __add__(self, other):
		'''Plus'''
		return Size(int.__add__(self, other))

	def __mod__(self, absolut):
		''' % : Percentage of'''
		return f'{int.__mul__(self, 100).__floordiv__(absolut)} %'

class WinPopen(Popen):
	'''Popen with startupinfo'''

	def __init__(self, cmd):
		'''Create process'''
		self._cmd = cmd
		startupinfo = STARTUPINFO()
		startupinfo.dwFlags |= STARTF_USESHOWWINDOW
		super().__init__(cmd,
			stdout = PIPE,
			stderr = PIPE,
			encoding = 'utf-8',
			errors = 'ignore',
			universal_newlines = True,
			startupinfo = startupinfo
		)

class Drives:
	'''Use WMI to get infos about drives'''

	NTFS_LABEL_CHARS = r'abcdefghijklmnopqrstuvwxyz0123456789!§$%&()@-_#=[]{}€'
	FAT_LABEL_CHARS = r'abcdefghijklmnopqrstuvwxyz0123456789!§$%&()@-_#'

	def __init__(self):
		'''Connect to API'''			
		self._conn = WMI()

	def get_occupied_volumes(self):
		'''Get IDs of volumes that are in use'''
		return {volume.Name.rstrip('\\') for volume in self._conn.Win32_Volume() if volume.Name != volume.DeviceID}

	def get_logical(self):
		'''Get logical disks'''
		log_disks = dict()
		for log_disk in self._conn.Win32_LogicalDisk():
			log_disks[log_disk.DeviceID] = dict()
			try:
				log_disks[log_disk.DeviceID]['VolumeName'] = log_disk.VolumeName
			except AttributeError:
				log_disks[log_disk.DeviceID]['VolumeName'] = ''
			try:
				log_disks[log_disk.DeviceID]['FileSystem'] = log_disk.FileSystem
			except AttributeError:
				log_disks[log_disk.DeviceID]['FileSystem'] = ''
			try:
				log_disks[log_disk.DeviceID]['Size'] = Size(log_disk.Size)
			except TypeError:
				log_disks[log_disk.DeviceID]['Size'] = None
		return log_disks

	def get_physical(self):
		'''Get physical disks'''
		drives = dict()
		for drive in self._conn.Win32_DiskDrive():
			drives[drive.DeviceID] = dict()
			for attr in (
				'Caption',
				'MediaType',
				'InterfaceType',
				'Manufacturer',
				'Model',
				'Name',
				'Size',
			):
				try:
					value = getattr(drive, attr)
					if attr == 'Size' and value is not None:
						drives[drive.DeviceID][attr] = Size(value)
					else:
						drives[drive.DeviceID][attr] = value
				except (AttributeError, TypeError):
					drives[drive.DeviceID][attr] = None
		return drives

	def get_drive_info(self, device_id):
		'''Get info about given drive'''
		for drive in self._conn.Win32_DiskDrive():
			if drive.DeviceID == device_id:
				info = dict()
				for attr in (
					'Caption',
					'Description',
					'Size',
					'InterfaceType', 
					'MediaType',
					'Manufacturer',
					'Model',
					'SerialNumber',
					'FirmwareRevision'
				):
					try:
						value = getattr(drive, attr)
						if attr == 'Size' and value is not None:
							info[attr] = Size(value)
						else:
							info[attr] = value
					except (AttributeError, TypeError):
						info[attr] = None
				return info

	def get_parents(self):
		'''Return dict LOGICALDRIVE: PHYSICALDRIVE'''
		disk2part = {(rel.Antecedent.DeviceID, rel.Dependent.DeviceID)
			for rel in self._conn.Win32_DiskDriveToDiskPartition()
		}
		part2logical = {(rel.Antecedent.DeviceID, rel.Dependent.DeviceID)
			for rel in self._conn.Win32_LogicalDiskToPartition()
		}
		return {logical: disk
			for disk, part_disk in disk2part
			for part_log, logical in part2logical
			if part_disk == part_log
		}

	def get_parent_of(self, device_id):
		'''Get parent of given device'''
		if device_id.startswith('\\\\.\\PHYSICALDRIVE'):
			return device_id
		try:
			return self.get_parents()[device_id]
		except KeyError:
			return

	def get_children_of(self, device_id):
		'''Return logical drives / partitions of given physical drive'''
		part2logical = {rel.Antecedent.DeviceID: rel.Dependent.DeviceID
			for rel in self._conn.Win32_LogicalDiskToPartition()
		}
		return {part2logical[rel.Dependent.DeviceID] for rel in self._conn.Win32_DiskDriveToDiskPartition()
			if rel.Antecedent.DeviceID == device_id and rel.Dependent.DeviceID in part2logical
		}

	def dump(self):
		'''Return list of all drives'''
		parents = self.get_parents()
		log_disks = self.get_logical()
		drives = dict()
		for device_id, drive_dict in self.get_physical().items():
			drive = {'DeviceID': device_id} | drive_dict
			drive['Partitions'] = list()
			for log_id, disk_id in parents.items():
				if disk_id == device_id:
					drive['Partitions'].append({'DeviceID': log_id} | log_disks[log_id])
			try:
				drives[int(device_id.lstrip('\\\\.\\PHYSICALDRIVE'))] = drive
			except ValueError:
				pass
		return [drives[i] for i in sorted(drives.keys())]

	def get_system_ids(self):
		'''Get ids of system drives'''
		ids = set()
		for os_drive in self._conn.Win32_OperatingSystem():
			if os_drive.SystemDrive:
				ids.add(os_drive.SystemDrive)
				ids.add(self.get_parent_of(os_drive.SystemDrive))
		return ids

	def bad_label(self, label, fs):
		'''Check if string would be a valid file system label'''
		if fs == 'ntfs':
			max_len = 32
			valid_chars = self.NTFS_LABEL_CHARS
		elif fs == 'exfat':
			max_len = 15
			valid_chars = self.FAT_LABEL_CHARS
		else:
			max_len = 11
			valid_chars = self.FAT_LABEL_CHARS
		if len(label) > max_len:
			return max_len
		for char in label:
			if char.lower() not in valid_chars:
				return char

	def get_free_id(self):
		'''Get first volume ID that is not used'''
		occupied = self.get_occupied_volumes()
		for letter in 'DEFGHIJKLMNOPQRSTUVWXYZ':
			id_ = f'{letter}:'
			if not Path(id_).exists() and not id_ in occupied:
				return id_

	def diskpart(self, drive_id, script_path, pt='gpt', fs='ntfs', label='Volume', id_=None):
		'''Create partition table and partition using diskpart'''
		script = f'select disk {drive_id.lstrip("\\\\.\\PHYSICALDRIVE")}\nclean\nconvert {pt}\n'
		if fs:
			script += f'create partition primary\nformat quick fs={fs} label={label}\n'
			if id_:
				script += f'assign letter={id_[0]}\n'
		script_path.write_text(script)
		proc = WinPopen([f'diskpart', '/s', f'{script_path}'])
		for line in proc.stdout:
			Logger.debug(line.strip())
		proc.wait()
		script_path.unlink()
