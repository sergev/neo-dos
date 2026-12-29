# What is left of Windows 98

Neo-DOS grew out of [Neo98](https://github.com/horvath456/neo98), which runs
Windows 98 programs without booting Windows. That is no longer the goal here.
The code is still in the repository until it is removed; the MS-DOS program does
not use it. Nothing on the pages below is about MS-DOS 7.1 on a machine of its
own, for which see [MSDOS.md](MSDOS.md).

- The commands of `neo.py` for it are `win98-setup`, `win98-run`, `win98-build`,
  `app`, `dmg`, `cli`, `build-cli` and `sdk-build`.
  [WINDOWS-98-BUILDING.md](WINDOWS-98-BUILDING.md) describes them.
- `src/` is its runtime, except for the files in `DOS_SOURCES` of
  `tools/native_app.py` and the headers they use. `x86_*` and `win16_*`
  translate the calls of Windows programs, `user*` and `gdi*` are the window and
  drawing engine, and `win98_*` is behavior that does not depend on the host.
  `src/dll_routes.h` decides which DLLs are reimplemented and which run as
  original code.
- `tools/neo98_host.cpp` (Mac) and `tools/neo98_linux.cpp` (Linux) are its
  windows. `fex/`, `sdk/` and the Unicorn part of `unicorn/` serve only it;
  DOSBox Pure, which Neo-DOS needs, is pinned in `unicorn/dependencies.json` too.
- CI and the release workflow still build it.
- [KNOWN-GAPS.md](KNOWN-GAPS.md) lists what it lacks.

## Pages about its behavior

Comments in the code refer to these pages, so they stay as long as the code
does. They call the project Neo98.

### Installing and running

- [The first start after setup](FIRST-START.md)
- [The FreeDOS boot sector](FREEDOS-BOOT.md)
- [Updates](UPDATES.md)
- [Restarting Windows](RESTART.md)
- [The safe mode](SAFE-MODE.md)
- [Drives that are folders of the host](HOST-DRIVES.md)
- [What Windows programs cost the host in memory](HOST-MEMORY.md)
- [Performance where a user waits](PERFORMANCE.md)
- [The environment of a program](ENVIRONMENT.md)
- [When a program does not start](PROGRAM-START-ERRORS.md)
- [Dr. Watson](DR-WATSON.md)
- [Native ARM64 programs](ARM64-APPS.md)
- [.NET programs](DOTNET.md)

### Windows, menus and input

- [What a hook sees when a window is made](WINDOW-CREATION.md)
- [The order of windows](WINDOW-ORDER.md)
- [Activation between queues](ACTIVATION-QUEUES.md)
- [Who paints a window's frame](FRAME-PAINT.md)
- [Hook types](HOOK-TYPES.md)
- [Controls](CONTROLS.md)
- [The combo box](COMBO-BOX.md)
- [The keys of a property sheet](PROPERTY-SHEET-KEYS.md)
- [The loop of a tracked menu](MENU-LOOP.md)
- [Popup menus and the menu bar](POPUP-MENUS.md)
- [The system menu](SYSTEM-MENU.md)
- [The Start menu and the taskbar](START-MENU.md)
- [The messages of the mouse](MOUSE-MESSAGES.md)
- [The keyboard layout](KEYBOARD-MAP.md)
- [USER timers](USER-TIMERS.md)
- [Drag and drop of files](DRAG-AND-DROP.md)
- [The accessibility settings and High Contrast](ACCESSIBILITY.md)

### Drawing, printing, sound and video

- [GDI against Windows 98, item by item](GDI-COMPARE.md)
- [Bitmaps into DIBs of fewer colours](DIB-DEPTHS.md)
- [Bitmaps in a metafile](METAFILES.md)
- [Changing the display mode](DISPLAY-MODE.md)
- [The font size of the display](FONT-SIZE.md)
- [The DirectX of the installed Windows](DIRECTX-VERSIONS.md)
- [DirectShow: Windows Media Player and ActiveMovie](DIRECTSHOW.md)
- [Printing](PRINTER-DRAWING.md)
- [Printing to FILE:](PRINT-TO-FILE.md)
- [The sounds of events](EVENT-SOUNDS.md)
- [The wave mapper's devices and the mixer's levels](SOUND-MAPPER.md)

### System services and settings

- [Critical sections shared between processes](CRITICAL-SECTIONS.md)
- [Shared sections and the modules of a process](SHARED-SECTIONS.md)
- [Views of file mappings](FILE-MAPPINGS.md)
- [Search patterns of FindFirstFile](FILE-SEARCH.md)
- [FormatMessage](FORMAT-MESSAGE.md)
- [Locales](LOCALES.md)
- [Regional Settings: what is stored, and typed text](REGIONAL-SETTINGS.md)
- [The Control Panel of Windows 98](CONTROL-PANEL.md)
- [OK in the Network applet](NETWORK-APPLET.md)
- [Windows Help](WINDOWS-HELP.md)

### 16-bit programs

- [Window classes and procedures of 16-bit programs](WIN16-WINDOWS.md)
- [Entries of the 16-bit system modules](WIN16-ENTRIES.md)
- [Interrupts of 16-bit Windows programs](WIN16-INTERRUPTS.md)
- [The local atoms of 16-bit programs](WIN16-ATOMS.md)
- [The string functions of 16-bit programs](WIN16-STRINGS.md)
- [The 16-bit MMSYSTEM](WIN16-MMSYSTEM.md)
- [TOOLHELP for 16-bit programs](WIN16-TOOLHELP.md)

### DOS boxes of Windows

- [How the window of a DOS program starts](DOS-WINDOW-START.md)
- [The memory of a DOS program in an MS-DOS window](DOS-WINDOW-MEMORY.md)
- [The system menu of the MS-DOS window](DOS-WINDOW-MENU.md)
- [The mouse of a DOS window](DOS-WINDOW-MOUSE.md)
- [The clipboard for DOS programs](DOS-WINDOW-CLIPBOARD.md)
- [Paste into the MS-DOS window](DOS-WINDOW-PASTE.md)
- [Hooks of the session in the MS-DOS window](DOS-WINDOW-HOOKS.md)
