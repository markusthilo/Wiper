# -*- mode: python ; coding: utf-8 -*-

wiper_a = Analysis(
    ['wiper.py'],
    pathex=[],
    binaries=[],
    datas=[],
    hiddenimports=[],
    hookspath=[],
    hooksconfig={},
    runtime_hooks=[],
    excludes=[],
    noarchive=False,
    optimize=0,
)
wiper_pyz = PYZ(wiper_a.pure)
wiper_exe = EXE(
    wiper_pyz,
    wiper_a.scripts,
    [],
    exclude_binaries=True,
    name='wiper',
    debug=False,
    bootloader_ignore_signals=False,
    strip=False,
    upx=True,
    console=False,
    uac_admin=True,
    disable_windowed_traceback=False,
    argv_emulation=False,
    target_arch=None,
    codesign_identity=None,
    entitlements_file=None,
    icon=['appicon.ico'],
)

coll = COLLECT(
    wiper_exe,
    wiper_a.binaries,
    wiper_a.datas,
    strip=False,
    upx=True,
    upx_exclude=[],
    name='wiper',
)
