# Bytevite: A programming language engineered from the ground up in C++

Language Design & Development: Amash Shafi Jami (AmashOnBlitz)  
Visual Studio Extension: Aabis

> [!NOTE]
> This project has already past it first release, however, is having rapid changes.

## Documentation 
For documentation visit -> [Bytevite Documentation](https://bytevite.com/bytevite/docs/)

## Installation

There are two ways to get Bytevite: download the latest installer or build from source.

### Option 1: Installer

Download the latest release:

| Platform | Download |
|---|---|
| Windows (Microsoft Store, recommended) | [Get it on the Microsoft Store](https://apps.microsoft.com/detail/9p7h92lsm99l?hl=en-US&gl=US) |
| Windows (x64) | [Bytevite Windows Installer](https://github.com/AmashOnBlitz/Bytevite/releases/latest/download/Bytevite-Setup.exe) |
| macOS (Apple Silicon) | [Bytevite macOS Installer](https://github.com/AmashOnBlitz/Bytevite/releases/latest/download/Bytevite-macos-arm64.pkg) |
| Linux | Coming soon |

[View all releases](https://github.com/AmashOnBlitz/Bytevite/releases)

Run the installer and follow the steps. On macOS, run `xcode-select --install` once if you don't have the Command Line Tools.

### Option 2: Build from source

Get the source, then run all commands below from the repo root (the folder with `CMakeLists.txt`):

```
git clone https://github.com/AmashOnBlitz/Bytevite.git
cd Bytevite
```

#### Windows

You need Visual Studio Build Tools (C++ workload), LLVM 19, CMake, Ninja, and vcpkg with zlib and zstd.

- If you don't have Visual Studio Build Tools (2022 or newer): install them and tick **Desktop development with C++**.
  e.g. `winget install Microsoft.VisualStudio.2022.BuildTools`, or get the latest from https://visualstudio.microsoft.com/downloads/ (Build Tools).
- If you don't have LLVM: `winget install LLVM.LLVM`.
- If you don't have CMake or Ninja: `winget install Kitware.CMake Ninja-build.Ninja`.
- If you don't have vcpkg: `git clone https://github.com/microsoft/vcpkg`, then run `bootstrap-vcpkg.bat` inside it.
- If you don't have zlib/zstd in vcpkg: `vcpkg install zlib:x64-windows-static zstd:x64-windows-static`.

In `CMakePresets.json` (`windows-base`), point these at wherever you installed them:
```
CMAKE_TOOLCHAIN_FILE = <your vcpkg>/scripts/buildsystems/vcpkg.cmake
BYTELET_LLVM_ROOT    = <your LLVM folder>
LLD_DIR              = <your LLVM folder>/lib/cmake/lld
```

Then open the **x64 Native Tools Command Prompt for VS** (from your installed Visual Studio), go to the repo root, and run:
```bat
cmake --preset x64-release
cmake --build out\windows\build\x64-release
cmake --install out\windows\build\x64-release
```
The compiler is at `out\windows\install\x64-release\bin\bytevite.exe`.

#### macOS

- If you don't have the Command Line Tools: `xcode-select --install`.
- If you don't have Homebrew: install it from https://brew.sh. The build script installs everything else (cmake, ninja, llvm, lld, zstd, zlib) for you.

From the repo root:
```bash
chmod +x scripts/*.sh
scripts/package_macos.sh
```
The compiler is at `out/macos/stage/bytevite/bin/bytevite`.

#### Linux

Coming soon.

### Check it works

```
bytevite --version
```
