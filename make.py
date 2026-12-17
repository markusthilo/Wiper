#!/usr/bin/env python3
# -*- coding: utf-8 -*-

from os import remove, system
from os.path import exists
from shutil import move, rmtree, which
from platform import system as platform_system

# Native MinGW on Windows, or cross-compiler on Linux/macOS
if platform_system() == 'Windows':
	PATH_TO_GCC = 'C:/mingw64/bin/gcc.exe'
else:
	PATH_TO_GCC = which('x86_64-w64-mingw32-gcc') or 'x86_64-w64-mingw32-gcc'

if __name__ == '__main__':	# start here
	print('Removing existing executables')
	if exists('zd-win.exe'):
		remove('zd-win.exe')
	if exists('wiper.exe'):
		remove('wiper.exe')
	if exists('_internal/'):
		rmtree('_internal/')
	print('Launching C compiler')
	gcc_cmd = f'{PATH_TO_GCC} -O2 -Wall -o zd-win.exe zd-win.c'
	exit_code = system(gcc_cmd)
	print(f'Exit code of "{gcc_cmd}": {exit_code}')
	if platform_system() == 'Windows':
		import PyInstaller.__main__
		print('Launching PyInstaller')
		PyInstaller.__main__.run(['--noconfirm', 'make.spec'])
		move('dist/wiper/wiper.exe', './')
		move('dist/wiper/_internal/', './')
		print('Cleaning up')
		if exists('build'):
			rmtree('build')
		if exists('dist'):
			rmtree('dist')
		if exists('__pycache__'):
			rmtree('__pycache__')
		if exists('classes/__pycache__'):
			rmtree('classes/__pycache__')
	else:
		print('Skipping PyInstaller (cross-build on non-Windows); zd-win.exe only')
	print('Done!')
	if exit_code != 0:
		print('C compiler exited with error building zd-win.exe!!!')
