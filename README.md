# build-installer.ps1 - LLVM/Clang lookup fix for plain shells

Patches the installer build script so it runs from plain PowerShell or the x64 Native Tools Command Prompt, not just from inside Visual Studio.

> [!NOTE]
> Without this patch, `build-installer.ps1` fails with `LLVM/Clang not found` the first time you run it from outside VS. The script loads `vcvars64.bat`, CMake detects the compiler switch, wipes the cache, and re-runs without the `BYTELET_LLVM_ROOT` env var that VS IDE sets for you.

## What changed

Only `build-installer.ps1`. Two new options, both with baked-in defaults so `BUILD.cmd` works with no flags on the maintainer's box:

| Flag | Default | What it does |
|---|---|---|
| `-LlvmRoot <path>` | `C:\Amash\Programs\Environments\LLVM_CLANG` | LLVM/Clang install root (folder containing `bin\clang.exe`). Sets `BYTELET_LLVM_ROOT` and `CMAKE_PREFIX_PATH` for the cmake process. |
| `-Clean` | off | Wipes `out\windows\build\x64-release` before configuring. Use this once after switching compilers, to stop CMake from re-running twice. |
| `-IsccPath <path>` | `C:\Amash\Apps\Temporary\Inno Setup 6\ISCC.exe` | Explicit `ISCC.exe`. Already auto-detected, now also falls back to the built-in default. |

`-LlvmRoot` resolution order: `-LlvmRoot` > `$env:BYTELET_LLVM_ROOT` > `clang.exe` on PATH > `%ProgramFiles%\LLVM` > built-in default.

## Run it

From the repo root:

```bat
build
```

That's it. No flags needed on the maintainer's machine.

Override only what's different on another machine:

```powershell
.\BUILD.cmd -LlvmRoot "D:\LLVM" -IsccPath "D:\Inno Setup 6\ISCC.exe"
```

After a compiler switch (the `you have changed variables that require your cache to be deleted` message), run once with `-Clean`:

```powershell
.\BUILD.cmd -Clean
```

## Why it failed before

The script loads `vcvars64.bat`, which puts `cl.exe` on PATH. The `x64-release` preset picks `cl.exe`. But the existing cache was made with a different compiler (the one VS IDE used), so CMake prints `you have changed variables that require your cache to be deleted`, wipes the cache, and re-runs. That second pass can't find LLVM because `BYTELET_LLVM_ROOT` isn't set in your shell.

The first pass printed `LLVM version: 23.1.4` right before the failure. That's cached values from the previous run, not a fresh detection.

## Files

| File | Purpose |
|---|---|
| `build-installer.ps1` | Drop over your `installer\build-installer.ps1` |
| `BUILD.cmd` | Unchanged, but included for completeness (already forwards `%*`) |

## Check it works

```
build
```

Should print `LLVM root: C:\Amash\Programs\Environments\LLVM_CLANG` and proceed to configure, build, install, and package.
