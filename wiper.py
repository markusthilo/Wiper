#!/usr/bin/env python3
# -*- coding: utf-8 -*-

__application__ = 'Wiper'
__description__ = 'Windows GUI tool to securely wipe drives with option to treat SSDs gently.'
__version__ = '0.3.0-rc2_2026-02-26'
__status__ = 'Testing'
__license__ = 'GPL-3'
__author__ = 'Markus Thilo'
__email__ = 'markus.thilo@prton.me'

from sys import executable as __executable__
from ctypes import windll
from pathlib import Path
from subprocess import run
from traceback import format_exc
from tkinter import Tk, PhotoImage, StringVar, BooleanVar, Checkbutton, Toplevel
from tkinter.font import nametofont
from tkinter.ttk import Frame, Label, Entry, Button, Combobox, Treeview
from tkinter.ttk import Scrollbar, Spinbox, Progressbar
from tkinter.scrolledtext import ScrolledText
from tkinter.messagebox import showerror, askokcancel, askyesno, askyesnocancel, showwarning, showinfo
from idlelib.tooltip import Hovertip
from worker import WorkThread
from classes_wiper import Config, Json, Settings, Drives

class Gui(Tk):
	'''GUI look and feel'''

	def __init__(self):
		'''Open application window'''
		self._app_dir_path = Path(__file__).parent if Path(__executable__).stem.startswith('python') else Path(__executable__).parent
		self.config = Config(self._app_dir_path)
		self.config.application = f'{__application__} v{__version__}'
		self._defs = Json(self.config.gui_path)
		self.settings = Settings(self.config)
		try:
			self.labels = Json(self.config.labels_dir_path / self.config.labels[self.settings.lang])
		except:
			self.labels = Json(self.config.labels_dir_path / self.config.labels[self.config.default_lang])
		self._drives = Drives()	# object for everything around drives
		self._work_thread = None	# thread doing the work while running
		self.settings.target_id = None	# id of the drive to wipe
		self._drive_dump = None	# to check for changes
		self._forbidden_ids = self._drives.get_system_ids()	# drives not to be selected
		drive_id = f'{Path(__file__).drive}'	# prevent wiping drive of this application
		self._forbidden_ids.add(drive_id)	# to prevent to wipe system and apps
		if parent_id := self._drives.get_parent_of(drive_id):
			self._forbidden_ids.add(parent_id)
		if drive_id := f'{Path().home().drive}':
			self._forbidden_ids.add(drive_id)
			if parent_id := self._drives.get_parent_of(drive_id):
				self._forbidden_ids.add(parent_id)
		super().__init__()	# initialize Tk
		self.title(self.config.application)	### gui ###
		self.iconphoto(True, PhotoImage(file=self._app_dir_path / self._defs.appicon))
		self.protocol('WM_DELETE_WINDOW', self._quit_app)
		self._font = nametofont('TkTextFont').actual()
		self.resizable(True, True)
		for row, (weight, min_height) in enumerate(zip(self._defs.row_weights, self._defs.row_min_heights)):
			self.rowconfigure(row, weight=weight, minsize=self._font['size'] * min_height)
		for column, (weight, min_width) in enumerate(zip(self._defs.column_weights, self._defs.column_min_widths)):
			self.columnconfigure(column, weight=weight, minsize=self._font['size'] * min_width)
		self._pad = int(self._font['size'] * self._defs.pad_factor)
		self._id_width = self._font['size'] * self._defs.tree_id
		self._info_width = self._font['size'] * self._defs.tree_info
		self._size_width = self._font['size'] * self._defs.tree_size
		self._drive_frame = Frame(self)	### drive tree ###
		self._drive_frame.grid(row=0, column=0, columnspan=3, sticky='nsew', padx=self._pad, pady=self._pad)
		self._start_text = StringVar(value=self.labels.select_target)	
		self._start_button = None
		self._drive_tree = Treeview(self._drive_frame,
			selectmode = 'browse',
			columns = ('Info', 'Size'),
			show = 'tree'
		)
		self._drive_tree.column('#0', width=self._id_width, stretch='no')
		self._drive_tree.column('Info', minwidth=self._info_width, stretch='yes') 
		self._drive_tree.column('Size', width = self._size_width, stretch='no')
		self._drive_tree.tag_configure('forbidden', foreground=self._defs.red_fg, background=self._defs.red_bg)
		self._gen_drive_tree()
		self._drive_tree.pack(side='left', expand=True, fill='both')
		self._drive_tree.bind('<Button-1>', self._select_drive)
		vsb = Scrollbar(self._drive_frame, orient='vertical', command=self._drive_tree.yview)
		vsb.pack(side='right', fill='y')
		self._drive_tree.configure(yscrollcommand=vsb.set)
		Hovertip(self._drive_frame, self.labels.drive_tip)
		self._rev_tasks = dict(zip(self.labels.tasks.values(), self.labels.tasks.keys()))	### task ###
		self._task_box = Combobox(self, values=tuple(self.labels.tasks.values()), state='readonly')
		self._task_box.grid(row=1, column=0, columnspan=3, sticky='nwe', padx=self._pad, pady=(0, self._pad))
		self._task_box.bind('<<ComboboxSelected>>', self._task_event)
		Hovertip(self._task_box, self.labels.task_tip)
		frame = Frame(self)	### wipe blocksize ###
		frame.grid(row=2, column=0, sticky='nwe', padx=self._pad, pady=(0, self._pad))
		Label(frame, text=f'{self.labels.wipe_blocksize}:').pack(side='left')
		self._wipe_bs_box = Spinbox(frame, from_=4096, to=1048576, increment=4096, width=self._defs.box_width)
		self._wipe_bs_box.pack(side='right')
		Hovertip(frame, self.labels.wipe_blocksize_tip)
		frame = Frame(self)	### verify blocksize ###
		frame.grid(row=2, column=1, sticky='nwe', padx=self._pad, pady=(0, self._pad))
		Label(frame, text=f'{self.labels.verify_blocksize}: ').pack(side='left')
		self._verify_bs_box = Spinbox(frame, from_=4096, to=1048576, increment=4096, width=self._defs.box_width)
		self._verify_bs_box.pack(side='right')
		Hovertip(frame, self.labels.verify_blocksize_tip)
		frame = Frame(self)	### value ###
		frame.grid(row=2, column=2, sticky='nwe', padx=self._pad, pady=(0, self._pad))
		Label(frame, text=f'{self.labels.value}:').pack(side='left')
		self._value_box = Spinbox(frame, values=tuple(f'{b:02x}' for b in range(0x100)), width=self._defs.box_width)
		self._value_box.pack(side='right')
		Hovertip(frame, self.labels.value_tip)
		frame = Frame(self)	### offset ###
		frame.grid(row=3, column=0, sticky='nwe', padx=self._pad, pady=(0, self._pad))
		Label(frame, text=f'{self.labels.offset}: ').pack(side='left')
		self._offset_box = Spinbox(frame, from_=0, to=0x7ffff0000, increment=4096, width=self._defs.box_width)
		self._offset_box.pack(side='right')
		Hovertip(frame, self.labels.offset_tip)
		frame = Frame(self)	### omit ###
		frame.grid(row=3, column=1, sticky='nwe', padx=self._pad, pady=(0, self._pad))
		Label(frame, text=f'{self.labels.omit}: ').pack(side='left')
		self._omit_box = Spinbox(frame, from_=0, to=0x7ffff0000, increment=4096, width=self._defs.box_width)
		self._omit_box.pack(side='right')
		Hovertip(frame, self.labels.omit_tip)
		frame = Frame(self)	### guess blocks ###
		frame.grid(row=3, column=2, sticky='nwe', padx=self._pad, pady=(0, self._pad))
		Label(frame, text=f'{self.labels.g_blocks}: ').pack(side='left')
		self._g_blocks_box = Spinbox(frame, from_=1, to=0x7fffffff, width=self._defs.box_width)
		self._g_blocks_box.pack(side='right')
		Hovertip(frame, self.labels.g_blocks_tip)
		frame = Frame(self)	### max errors ###
		frame.grid(row=4, column=0, sticky='nwe', padx=self._pad, pady=(0, self._pad))
		Label(frame, text=f'{self.labels.max_errors}: ').pack(side='left')
		self._max_errors_box = Spinbox(frame, from_=0, to=0xffff, width=self._defs.box_width)
		self._max_errors_box.pack(side='right')
		Hovertip(frame, self.labels.max_errors_tip)
		frame = Frame(self)	### max retries ###
		frame.grid(row=4, column=1, sticky='nwe', padx=self._pad, pady=(0, self._pad))
		Label(frame, text=f'{self.labels.max_retries}:').pack(side='left')
		self._max_retries_box = Spinbox(frame, from_=0, to=0xffff, width=self._defs.box_width)
		self._max_retries_box.pack(side='right')
		Hovertip(frame, self.labels.max_retries_tip)
		self._rev_create = dict(zip(self.labels.create.values(), self.labels.create.keys()))	### create ###
		self._create_box = Combobox(self, values=tuple(self._rev_create), state='readonly')
		self._create_box.grid(row=5, column=0, sticky='nwe', padx=self._pad, pady=(0, self._pad))
		Hovertip(self._create_box, self.labels.create_tip)
		self._rev_fs = dict(zip(self.labels.fs.values(), self.labels.fs))	### fs ###
		self._fs_box = Combobox(self, values=tuple(self._rev_fs), state='readonly')
		self._fs_box.grid(row=5, column=1, sticky='nwe', padx=self._pad, pady=(0, self._pad))
		Hovertip(self._fs_box, self.labels.fs_tip)
		frame = Frame(self)	### label ###
		frame.grid(row=4, rowspan=2, column=2, sticky='swe', padx=self._pad, pady=(0, self._pad))
		Label(frame, text=f'{self.labels.label}:').pack(fill='x', expand=True)
		self._label = StringVar(value=self.settings.label)
		self._label_entry = Entry(frame, textvariable=self._label)
		self._label_entry.pack(fill='x', expand=True)
		Hovertip(frame, self.labels.label_tip)
		frame = Frame(self)	### log head line ###
		frame.grid(row=6, column=0, columnspan=3, sticky='swe', padx=self._pad, pady=(0, self._pad))
		Label(frame, text=f'{self.labels.head_line}:').pack(side='left')
		self._head_line = StringVar(value=self.settings.head_line)
		self._head_line_entry = Entry(frame, textvariable=self._head_line)
		self._head_line_entry.pack(side='right', fill='x', expand=True)
		Hovertip(frame, self.labels.head_line_tip)
		self._info_label = Label(self)	### info label ###
		self._info_label.grid(row=7, column=0, sticky='nsw', padx=self._pad, pady=(0, self._pad))
		self._label_fg = self._info_label.cget('foreground')
		self._label_bg = self._info_label.cget('background')
		self._start_button = Button(self,	### start ###
			textvariable=self._start_text, command=self._start, state='disabled', width=self._defs.start_button_width)
		self._start_button.grid(row=7, column=1, columnspan=2, sticky='ne', padx=self._pad, pady=(0, self._pad))
		Hovertip(self._start_button, self.labels.wipe_tip)
		self._info_newline = True	### info text ###
		self._info_text = ScrolledText(self, font=(self._font['family'], self._font['size']), padx=self._pad, pady=self._pad)
		self._info_text.grid(row=8, column=0, columnspan=3, sticky='nsew',
			ipadx=self._pad, ipady=self._pad, padx=self._pad, pady=self._pad)
		self._info_text.bind('<Key>', lambda dummy: 'break')
		self._info_text.configure(state='disabled')
		self._info_fg = self._info_text.cget('foreground')
		self._info_bg = self._info_text.cget('background')
		frame = Frame(self)	### language selector ###
		frame.grid(row=9, column=0, sticky='nwe', padx=self._pad, pady=(0, self._pad))
		Label(frame, text=f'{self.labels.language}:').pack(side='left')
		self._lang_selector = Combobox(frame, values=tuple(self.config.labels.keys()), state='readonly')
		self._lang_selector.pack(side='right')
		self._lang_selector.set(self.settings.lang)
		self._lang_selector.bind('<<ComboboxSelected>>', self._lang_event)
		Hovertip(frame, self.labels.language_tip)
		self._shutdown = BooleanVar(value=False)	### shutdown after finish
		self._shutdown_button = Checkbutton(self,
			text = self.labels.shutdown,
			variable = self._shutdown,
			command = self._toggle_shutdown
		)
		self._shutdown_button.grid(row=9, column=1, sticky='nsw', padx=self._pad, pady=(0, self._pad))
		Hovertip(self._shutdown_button, self.labels.shutdown_tip)
		self._quit_text = StringVar(value=self.labels.quit)	### quit ###
		self._quit_button = Button(self, textvariable=self._quit_text, command=self._quit_app)
		self._quit_button.grid(row=9, column=2, sticky='nse', padx=self._pad, pady=(0, self._pad))
		Hovertip(self._quit_button, self.labels.quit_tip)
		self.settings.wipe_bs = self.config.default_wipe_ssd_bs if self.settings.task[0] == 's' else self.config.default_wipe_hdd_bs
		self.settings.offset = self.config.default_vg_offset if self.settings.task in 'vg' else self.config.default_w_offset
		self.settings.omit = self.config.default_vg_omit if self.settings.task in 'vg' else self.config.default_w_omit
		self._set_settings()
		self.update_idletasks()	# set minimal size of window
		self.minsize(int(self._defs.min_width_factor * self.winfo_width()),int(self._defs.min_height_factor * self.winfo_height()))
		if windll.shell32.IsUserAnAdmin() == 0:
			msg = self.labels.admin_required.replace('%', __application__)
			showerror(self.labels.error, msg)
			raise SystemExit(msg)
		self._refresh_counter = 0	# to check devices every 2 seconds
		self._warning_state = 'disabled'	# no warning info
		self._refresh_loop()	# handle warning and observe drives

	def _gen_drive_tree(self):
		'''Refresh drive tree'''
		try:
			new_drive_dump = self._drives.dump()
		except:
			new_drive_dump = self._drive_dump
		if new_drive_dump != self._drive_dump:
			self._drive_dump = new_drive_dump
			self._drive_tree.delete(*self._drive_tree.get_children())
			current_ids = set()
			for drive_dict in self._drive_dump:
				drv_id = drive_dict['DeviceID']
				current_ids.add(drv_id)
				infos = list()
				if drive_dict['Caption']:
					infos.append(drive_dict['Caption'])
				if drive_dict['MediaType']:
					infos.append(drive_dict['MediaType'])
				if drive_dict['InterfaceType']:
					infos.append(drive_dict['InterfaceType'])
				values = (', '.join(infos), drive_dict['Size'] if drive_dict['Size'] else '')
				if drv_id in self._forbidden_ids:
					self._drive_tree.insert('', 'end', text=drv_id, values=values, iid=drv_id, open=True, tags='forbidden')
				else:
					self._drive_tree.insert('', 'end', text=drv_id, values=values, iid=drv_id, open=True)
				for part_dict in drive_dict['Partitions']:
					part_id = part_dict['DeviceID']
					current_ids.add(part_id)
					infos = list()
					if part_dict['VolumeName']:
						infos.append(part_dict['VolumeName'])
					if part_dict['FileSystem']:
						infos.append(part_dict['FileSystem'])
					values = (', '.join(infos), part_dict['Size'] if part_dict['Size'] else '')
					if part_id in self._forbidden_ids:
						self._drive_tree.insert(drv_id, 'end', text=part_id, values=values, iid=part_id, tags='forbidden')
					else:
						self._drive_tree.insert(drv_id, 'end', text=part_id, values=values, iid=part_id)
			if not self.settings.target_id in current_ids and self._start_button:
				self._start_text.set(self.labels.select_target)
				self._start_button.configure(state='disabled')
				self.settings.target_id = None

	def _select_drive(self, event):
		'''Run when selecting drive'''
		if item := self._drive_tree.identify('item', event.x, event.y):
			if item in self._forbidden_ids:
				self._start_text.set(self.labels.select_target)
				self._start_button.configure(state='disabled')
				self.settings.target_id = None
				return
			self.settings.target_id = self._drives.get_parent_of(item)
			#self._get_task()
			self._start_button.configure(state='normal')
			self._info_text.configure(foreground=self._info_fg, background=self._info_bg)
			self._warning_state = 'stop'

	def _refresh_loop(self):
		'''Show flashing warning'''
		#self._get_task()
		if self._warning_state == 'enable':
			self._info_label.configure(text=self.labels.warning)
			self._warning_state = '1'
		if self._warning_state == '1':
			self._info_label.configure(foreground=self._defs.red_fg, background=self._defs.red_bg)
			self._warning_state = '2'
		elif self._warning_state == '2':
			self._info_label.configure(foreground=self._label_fg, background=self._label_bg)
			self._warning_state = '1'
		elif self._warning_state != 'disabled':
			self._info_label.configure(text= '', foreground=self._label_fg, background=self._label_bg)
			self._warning_state = 'disabled'
		self._refresh_counter += 1
		if self._refresh_counter > 3:
			self._refresh_counter = 0
			self._gen_drive_tree()
		self.after(500, self._refresh_loop)

	def _clear_info(self):
		'''Clear info text'''
		self._info_text.configure(state='normal')
		self._info_text.delete('1.0', 'end')
		self._info_text.configure(state='disabled')
		self._info_text.configure(foreground=self._info_fg, background=self._info_bg)
		self._warning_state = 'stop'

	def _adjust_bs(self, bs):
		'''Adjust block size'''
		try:
			bs = int(bs)
		except:
			return
		if bs < 4096:
			return 4096
		if bs > 1048576:
			return 1048576
		if bs % 4096 != 0:
			return int(bs / 4096) * 4096
		return bs

	def _adjust_size(self, size):
		'''Adjust offset end omit size'''
		try:
			size = int(size)
		except:
			return
		if size < 0:
			return 0
		if size > 0x7fff0000:
			return 0x7fff0000
		return size

	def _adjust_max(self, size):
		'''Adjust integer'''
		try:
			integer = int(value)
		except:
			return
		if integer < 0:
			return 0
		if integer > 0xffff:
			return 0xffff
		return integer

	def _get_settings(self):
		'''Get settings from GUI and store into self.settings'''
		try:	# get task
			self.settings.task = self._rev_tasks[self._task_box.get()]
		except:
			pass
		if self.settings.task[0] == 's':
			self.settings.wipe_bs = self.settings.wipe_ssd_bs
		elif self.settings.task[0] in 'ax':
			self.settings.wipe_bs = self.settings.wipe_hdd_bs
		if new := self._adjust_bs(self._wipe_bs_box.get()):	# get wipe blocksize
			self.settings.wipe_bs = new
		if new := self._adjust_bs(self._verify_bs_box.get()):	# get verify blocksize
			self.settings.verify_bs = new
		try:	# get value
			value = int(self._value_box.get(), 16)
		except:
			value = -1
		if value >= 0 and value <= 0xff:
			self.settings.value = value
		if new := self._adjust_size(self._offset_box.get()):	# get offset
			self.settings.offset = new
		if new := self._adjust_size(self._omit_box.get()):	# get omit
			self.settings.omit = new
		try:	# get blocks for g / check option
			blocks = int(self._g_blocks_box.get())
		except:
			blocks = -1
		if blocks > 0 and blocks <= 0x7fffffff:
			self.settings.g_blocks = blocks
		if new := self._adjust_max(self._max_errors_box.get()):	# get max errors
			self.settings.max_errors = new
		if new := self._adjust_max(self._max_retries_box.get()):	# get max retries
			self.settings.max_retries = new
		try:	# get create / gpt or mbr
			self.settings.create = self._rev_create[self.settings.create]
		except:
			pass
		try:	# get filesystem
			self.settings.fs = self._rev_fs[self._fs_box.get()]
		except:
			pass
		self.settings.label = self._label.get()	# get label
		self.settings.head_line = self._head_line.get()	# get log head line

	def _set_settings(self):
		'''Set settings to GUI'''
		self._task_box.set(self.labels.tasks[self.settings.task])
		if self.settings.task[0] in 'sax':	# state of wipe blocksize box and start button
			self._wipe_bs_box.config(state='normal')
			self._create_box.configure(state='normal')
			self._fs_box.configure(state='normal')
			self._label_entry.configure(state='normal')
			self._head_line_entry.configure(state='normal')
			if self.settings.target_id:
				self._start_text.set(self.labels.wipe.replace('%', self.settings.target_id))
		else:
			self._wipe_bs_box.configure(state='disabled')
			self._create_box.configure(state='disabled')
			self._fs_box.configure(state='disabled')
			self._label_entry.configure(state='disabled')
			self._head_line_entry.configure(state='disabled')
			if self.settings.target_id:
				self._start_text.set(self.labels.verify.replace('%', self.settings.target_id))
		if self.settings.task.endswith('v') or self.settings.task.endswith('g'):	# state of verify bs box
			self._verify_bs_box.config(state='normal')
		else:
			self._verify_bs_box.config(state='disabled')
		self._wipe_bs_box.set(self.settings.wipe_bs)
		self._verify_bs_box.set(self.settings.verify_bs)
		self._value_box.set(f'{self.settings.value:02x}')
		self._offset_box.set(self.settings.offset)
		self._omit_box.set(self.settings.omit)
		self._g_blocks_box.set(self.settings.g_blocks)
		self._max_retries_box.set(self.settings.max_retries)
		self._max_errors_box.set(self.settings.max_errors)
		self._create_box.set(self.labels.create[self.settings.create])
		self._fs_box.set(self.labels.fs[self.settings.fs])

	def _task_event(self, dummy_event):
		'''Triggered when task is selected'''
		self._get_settings()
		self._set_settings()

	def _start(self):
		'''Start wiping'''
		self._get_settings()
		target = self.settings.target_id
		if logical := self._drives.get_children_of(self.settings.target_id):
			target += f' ({", ".join(logical)})'
		if not self.settings.task in 'vg' and self.settings.create != 'none' and self.settings.fs != 'none':
			if returncode := self._drives.bad_label(self.settings.label, self.settings.fs):
				showerror(
					title=self.labels.error,
					message=self.labels.label_too_long.replace('%', f'{returncode}')
						if isinstance(returncode, int) else self.labels.label_bad_char.replace('%', returncode)
				)
				return
		if self.settings.create != 'none':
			size = self._drives.get_drive_info(self.settings.target_id)['Size']
			if size and size > 0x1FFFFFFFF00:
				if self.settings.create == 'mbr':
					answer = askyesnocancel(title=self.labels.warning, message=self.labels.from_mbr_to_gpt)
					if answer == True:
						self.settings.create = 'gpt'
						self._create_box.set(self.labels.create[self.settings.create])
					elif answer != False:
						return
				if self.settings.fs == 'fat32':
					answer = askyesnocancel(title=self.labels.warning, message=self.labels.from_fat32_to_exfat)
					if answer == True:
						self.settings.fs = 'exfat'
						self._fs_box.set(self.labels.fs[self.settings.fs])
					elif answer != False:
						return
		if self.settings.task[0] =='s':
			self.settings.ssd_bs = self.settings.wipe_bs
		elif self.settings[0] in 'ax':
			self.settings.hdd_bs = self.settings.wipe_bs
		if self.settings.task == 'vg':
			self.settings.vg_omit = new
			self.settings.vg_offset = new
		else:
			self.settings.w_omit = new
			self.settings.w_offset = new
		try:
			self.settings.save()
		except:
			showwarning(
				title = self.labels.warning,
				message = self.labels.save_settings_warning.replace('%', f'{self.settings.path}'))
		if self.settings.task != 'v' and not askokcancel(
				title = self.labels.warning,
				message = self.labels.wipe_warning.replace('%', target)
			):
				return
		self._start_button.configure(state='disabled')
		self._task_box.configure(state='disabled')
		self._wipe_bs_box.configure(state='disabled')
		self._verify_bs_box.configure(state='disabled')
		self._value_box.configure(state='disabled')
		self._offset_box.configure(state='disabled')
		self._omit_box.configure(state='disabled')
		self._max_errors_box.configure(state='disabled')
		self._max_retries_box.configure(state='disabled')
		self._create_box.configure(state='disabled')
		self._fs_box.configure(state='disabled')
		self._label_entry.configure(state='disabled')
		self._head_line_entry.configure(state='disabled')
		self._quit_text.set(self.labels.abort)
		self._clear_info()
		self._work_thread = WorkThread(self)
		self._work_thread.start()

	def _lang_event(self, dummy_event):
		'''Set label language'''
		self.settings.lang = self._lang_selector.get()

	def _toggle_shutdown(self):
		'''Toggle select switch to shutdown after finish'''
		if self._shutdown.get():
			self._shutdown.set(False)
			if askyesno(title=self.labels.warning, message=self.labels.shutdown_warning):
				self._shutdown.set(True)

	def _reset(self):
		'''Reset buttons'''
		self._start_text.set(self.labels.select_target)
		self._start_button.configure(state='disabled')
		self._task_box.configure(state='normal')
		self._value_box.configure(state='normal')
		self._max_errors_box.configure(state='normal')
		self._max_retries_box.configure(state='normal')
		self._set_settings()
		self._shutdown.set(False)
		self._quit_text.set(self.labels.quit)
		self._work_thread = None
		self.settings.target_id = None
		

	def _quit_app(self):
		'''Quit app or ask to abort process'''
		if self._work_thread:	
			if self._work_thread.kill_is_set():
				self._reset()
			else:
				if askokcancel(title=self.labels.warning, message=self.labels.abort_warning):
					self._work_thread.kill() # kill running work thread
				return
		self._get_settings()
		try:
			self.settings.save()
		except:
			pass
		self.destroy()

	def _enable_warning(self):
		'''Enable red text field and blinking Label'''
		self._info_text.configure(foreground=self._defs.red_fg, background=self._defs.red_bg)
		self._warning_state = 'enable'

	def _delay_shutdown(self):
		'''Delay shutdown and update progress bar'''
		if self._shutdown_cnt < self.config.shutdown_delay:
			self._shutdown_cnt += 1
			self._delay_progressbar.step(1)
			self._shutdown_window.after(1000, self._delay_shutdown)
		else:
			run(['shutdown', '/s'])

	def _shutdown_dialog(self):
		'''Show shutdown dialog'''
		self._shutdown_window = Toplevel(self)
		self._shutdown_window.title(self.labels.warning)
		self._shutdown_window.transient(self)
		self._shutdown_window.focus_set()
		self._shutdown_window.resizable(False, False)
		self._shutdown_window.grab_set()
		frame = Frame(self._shutdown_window, padding=self._pad)
		frame.pack(fill='both', expand=True)
		Label(frame,
			text = '\u26A0',
			font = (self._font['family'], self._font['size'] * self._defs.symbol_factor),
			foreground = self._defs.symbol_fg,
			background = self._defs.symbol_bg
		).pack(side='left', padx=self._pad, pady=self._pad)
		Label(frame, text=self.labels.shutdown_question, anchor='s').pack(
			side='right', fill='both', padx=self._pad, pady=self._pad
		)
		frame = Frame(self._shutdown_window, padding=self._pad)
		frame.pack(fill='both', expand=True)
		self._delay_progressbar = Progressbar(frame, mode='determinate', maximum=self.config.shutdown_delay)
		self._delay_progressbar.pack(side='top', fill='x', padx=self._pad, pady=self._pad)
		cancel_button = Button(frame, text=self.labels.cancel_shutdown, command=self._shutdown_window.destroy)
		cancel_button.pack(side='bottom', fill='both', padx=self._pad, pady=self._pad)
		self.update_idletasks()
		self._shutdown_cnt = 0
		self._delay_shutdown()
		self._shutdown_window.wait_window(self._shutdown_window)

	def echo(self, *args, end=None):
		'''Write message to info field (ScrolledText)'''
		msg = ' '.join(f'{arg}' for arg in args)
		self._info_text.configure(state='normal')
		if not self._info_newline:
			self._info_text.delete('end-2l', 'end-1l')
		self._info_text.insert('end', f'{msg}\n')
		self._info_text.configure(state='disabled')
		if self._info_newline:
			self._info_text.yview('end')
		self._info_newline = end != '\r'

	def finish(self, returncode):
		'''Run this when worker has finished copy process'''
		if returncode == True:
			showinfo(title=self.labels.info, message=self.labels.aborted_by_user)
			self._reset()
			return
		if self._shutdown.get():	### Shutdown dialog ###
			self._shutdown_dialog()
		if isinstance(returncode, Exception):
			self._enable_warning()
			showerror(
				title = self.labels.error, 
				message = f'{self.labels.aborted_on_error}\n\n{type(returncode)}:\n{returncode}\n\n{format_exc()}'
			)
		elif isinstance(returncode, str):
			self._enable_warning()
			showwarning(title=self.labels.warning, message=self.labels.process_returned.replace('%', returncode))
		elif not returncode:
			self._info_text.configure(foreground=self._defs.green_fg, background=self._defs.green_bg)
		self._reset()

if __name__ == '__main__':  # start here when run as application
	Gui().mainloop()
