#!/usr/bin/env python3
# -*- coding: utf-8 -*-

from pathlib import Path
from os import getpid
from threading import Thread, Event
from pythoncom import CoInitialize, CoUninitialize
from time import sleep
from classes import Logger as Log, Drives, WinPopen

class Wipe:
	'''Wipe disk'''

	def __init__(self, settings, config, labels, echo, kill):
		'''Create object'''
		self._settings = settings	# settings from gui
		self._config = config		# configuration from gui
		self._labels = labels		# labels from gui
		self._echo = echo			# method to show messages (print or from gui)
		self._kill = kill			# event to stop wipe process
		self._script_path = self._config.local_path / f'diskpart_{getpid():04x}.txt'	# path to script for diskpart
		self.assigned_id = None		# assigned volume after new partition was created

	def _run_zd(self, task, bs, offset, omit, value, max_errors, max_retries, target_id, g_blocks=None, msg=None):
		'''Run zd-win'''
		cmd = [self._config.zd_path]
		string = self._config.zd_path.name
		if task == 's':
			if bs == 4096:
				bs = None
		else:
			if bs == 65536:
				bs = None
			if task == 'g':
				cmd.extend(['-g', f'{g_blocks}'])
				string += f' -g {g_blocks}'
			else:
				cmd.append(f'-{task}')
				string += f' -{task}'
		if bs:
			cmd.extend(['-b', f'{bs}'])
			string += f' -b {bs}'
		if offset:
			cmd.extend(['-o', f'{offset}'])
			string += f' -o {offset}'
		if omit:
			cmd.extend(['-e', f'{omit}'])
			string += f' -e {omit}'
		if value:
			cmd.extend(['-f', f'{value:02x}'])
			string += f' -f {value:02x}'
		if max_errors != 200:
			cmd.extend(['-m', f'{max_errors}'])
			string += f' -m {max_errors}'
		if max_retries != 200:
			cmd.extend(['-r', f'{max_retries}'])
			string += f' -r {max_retries}'
		cmd.append(target_id)
		string += f' {target_id}'
		Log.info(self._labels.executing.replace('%', string))
		proc = WinPopen(cmd)
		for line in proc.stdout:
			stdout = line.strip()
			if stdout.startswith('...'):
				self._echo(f'{stdout}, {msg}' if msg else stdout, end='\r')
			elif stdout.startswith('Warning:'):
				Log.warning(stdout)
			elif stdout.startswith('Error:'):
				Log.error(stdout)
				errors = True
			elif stdout == '':
				self._echo('')
			else:
				Log.info(stdout)
			if self._kill.is_set():
				proc.terminate()
				proc.wait()
				return 'abort'
		if stderr := proc.stderr.read():
			return stderr

	def run(self):	
		'''Execute wipe process and/or verification'''
		self._drives = Drives()
		msg = f'{self._labels.drive}:\n'
		for attr, info in self._drives.get_drive_info(self._settings.target_id).items():
			if info:
				msg += f'\n{attr}: {info}'
		Log.info(f'{msg}\n\n')
		if self._settings.task[0] in 'sax':
			self._echo(f'\n{self._labels.additional_verify}\n')
			old_volume_ids = self._drives.get_children_of(self._settings.target_id)
			returncode = self._run_zd(
				self._settings.task[0],
				self._settings.wipe_bs,
				self._settings.offset,
				self._settings.omit,
				self._settings.value,
				self._settings.max_errors,
				self._settings.max_retries,
				self._settings.target_id,
				msg = self._labels.pending_verify if self._settings.task.endswith('v') else None
			)
			if returncode == 'abort':	# abort on user
				return 'abort' 
			if returncode:
				return Log.error(self._labels.wipe_failed.replace('%', returncode))
		if self._settings.task[-1] in 'vg':
			self._echo(f'\n{self._labels.verification}\n')
			returncode = self._run_zd(
				self._settings.task[-1],
				self._settings.verify_bs,
				self._settings.offset,
				self._settings.omit,
				self._settings.value,
				self._settings.max_errors,
				self._settings.max_retries,
				self._settings.target_id,
				g_blocks = self._settings.g_blocks if self._settings.task[-1] == 'g' else None
			)
			if returncode == 'abort':	# abort on user
				return 'abort'
			if returncode:
				return Log.error(self._labels.verification_failed.replace('%', returncode))
			Log.info(self._labels.verification_passed)
		if self._settings.task in 'vg' or self._settings.create == 'none':
			return
		if self._settings.fs == 'none':
			try:
				self._drives.diskpart(self._settings.target_id, self._script_path, pt=self._settings.create)
			except Exception as ex:
				Log.error(ex)
				return ex
			return
		Log.info(self._labels.running_diskpart)
		new_volume_id = None
		for id_ in old_volume_ids:
			if not Path(id_).exists():
				new_volume_id = id_
				break
		if not new_volume_id:
			new_volume_id = self._drives.get_free_id()
		try:
			self._drives.diskpart(self._settings.target_id, self._script_path,
				pt = self._settings.create,
				fs = self._settings.fs,
				label = self._settings.label,
				id_ = new_volume_id
			)
		except Exception as ex:
			Log.error(ex)
			return ex
		if not new_volume_id:
			return
		for attempt in range(self._config.assign_attempts):
			if Path(new_volume_id).exists():
				self.assigned_id = new_volume_id
				return
			sleep(1)
		return Log.error(self._labels.assign_error.replace('%', new_volume_id))

class WorkThread(Thread):
	'''The worker has to run as thread not to freeze GUI/Tk'''

	def __init__(self, gui):
		'''Pass arguments to worker'''
		self._finish = gui.finish
		self._settings = gui.settings
		self._config = gui.config
		self._labels = gui.labels
		self._echo = gui.echo
		super().__init__()
		self._kill_event = Event()
		self._worker = Wipe(gui.settings, gui.config, gui.labels, gui.echo, self._kill_event)

	def kill(self):
		'''Kill thread'''
		self._kill_event.set()

	def kill_is_set(self):
		'''Check if kill was set'''
		return self._kill_event.is_set()

	def run(self):
		'''Run thread'''
		head_line = self._settings.head_line if self._settings.head_line else self._labels.default_head_line
		log_head = f'{head_line}\n\n{self._labels.log_head.replace("%", self._config.application)}\n'
		try:
			log = Log(self._config,	head=log_head, echo=self._echo)	# start logging
		except Exception as ex:
			self._finish(ex)
		else:
			CoInitialize()
			returncode = self._worker.run()
			if returncode:
				log.info(self._labels.aborted)
			else:
				log.info(self._labels.finished)
			CoUninitialize()
			log.close()
			if self._worker.assigned_id:
				try:
					log.path.copy_into(self._worker.assigned_id)
				except Exception as ex:
					returncode = ex
			self._finish(returncode)