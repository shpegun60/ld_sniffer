# ld_sniffer

`ld_sniffer` is a Windows Qt wrapper around GNU `ld` for STM32CubeIDE and similar GCC-based toolchains.

It sits in front of the real linker, logs the invocation, runs the original linker normally, and can optionally mirror the same invocation into a patched linker that emits a linker JSON file for analysis.

## What It Does

- Keeps the original linker as the build source of truth.
- Optionally runs a patched linker after the original link step.
- Writes a linker JSON file next to the output ELF.
- Logs linker arguments, rewritten outputs, and wrapper activity.
- Can be injected into CubeIDE through the linker `-B<dir>` search path.

## How It Works

CubeIDE does not execute `ld_sniffer.exe` directly.

When you add `-B"<wrapper-dir>/"` to linker flags, `collect2` / GCC searches that directory for linker executables such as:

- `ld.exe`
- `ld.bfd.exe`
- `arm-none-eabi-ld.exe`
- `arm-none-eabi-ld.bfd.exe`

The build output directory for `ld_sniffer` contains wrapper aliases with these names. Those aliases forward to `ld_sniffer`, which then resolves:

- the original linker executable
- the patched linker executable

## Build

### Option 1: Qt Creator

1. Open [ld_sniffer.pro](/c:/Users/admin/Documents/my_workspace/gnu/gnu-tools-for-stm32/ld_sniffer/ld_sniffer.pro) in Qt Creator.
2. Select a Qt 6 MinGW kit.
3. Build `Debug` or `Release`.

The post-build step automatically deploys:

- Qt runtime DLLs
- MinGW runtime DLLs
- `platforms/qwindows.dll`
- `styles/qmodernwindowsstyle.dll`
- wrapper aliases:
  - `ld.exe`
  - `ld.bfd.exe`
  - `arm-none-eabi-ld.exe`
  - `arm-none-eabi-ld.bfd.exe`

### Option 2: Command Line

Example for Qt 6.10.1 + MinGW 13.1 on Windows:

```powershell
$env:Path='C:\Qt\Tools\mingw1310_64\bin;C:\Qt\6.10.1\mingw_64\bin;' + $env:Path
& 'C:\Qt\6.10.1\mingw_64\bin\qmake.exe' '.\ld_sniffer.pro'
& 'C:\Qt\Tools\mingw1310_64\bin\mingw32-make.exe'
```

If you want a separate build directory, run `qmake` and `mingw32-make` there instead.

## Configure ld_sniffer

Run `ld_sniffer.exe` without arguments to open the GUI.

Set:

- `CubeIDE path`
- `Patched linker directory`
- original linker paths
- patched linker paths

Then:

1. Click `Update Paths` if you want the GUI to rescan from the configured root directories.
2. Click `Save Settings`.

Runtime files are stored next to the wrapper executable:

- `ld_sniffer.ini`
- `ld_sniffer.log`
- `ld_sniffer_rules.json`

GUI example:

![ld_sniffer Qt GUI](img/Qt.png)

## Use in STM32CubeIDE

In CubeIDE, add the wrapper directory to linker flags, not the executable path.

Project settings:

1. `Project Properties`
2. `C/C++ Build`
3. `Settings`
4. `MCU/MPU GCC Linker`
5. `Miscellaneous`
6. `Other flags`

Add:

```text
-B"C:/path/to/ld_sniffer/build/Desktop_Qt_6_10_1_MinGW_64_bit-Debug/debug/"
```

Example:

```text
-B"C:/Users/admin/Documents/my_workspace/gnu/gnu-tools-for-stm32/ld_sniffer/build/Desktop_Qt_6_10_1_MinGW_64_bit-Debug/debug/"
```

## Expected Console Output

When the wrapper is active, the CubeIDE build console prints a footer similar to:

```text
[ld_sniffer] WARNING: this linker invocation is being intercepted by ld_sniffer.
[ld_sniffer] version: 1.0.0
[ld_sniffer] original linker directory: ...
[ld_sniffer] patched linker directory: ...
[ld_sniffer] json output: ...
```

CubeIDE console example:

![CubeIDE console output](img/cube.png)

## Notes

- The original linker still produces the real build artifacts.
- The patched linker writes temporary ELF/MAP outputs to a temporary directory and writes only the final JSON to the build directory.
- `ld_sniffer` does not auto-detect paths on startup. The user controls paths explicitly through the GUI and `Save Settings`.
- Interception rules are editable through `Settings -> Interception Rules...`.
