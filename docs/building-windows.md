# Building the Windows version

Untested: nobody has built this on Windows yet. The steps follow XeniOS's own
Windows build (`thirdparty/XeniOS/docs/building.md`) plus what this project
adds. If a step fails, keep the full error output and add it to NOTES.md.

The difference from XeniOS's normal build: the recompiled game code needs
clang, so the whole build uses **clang-cl** (Visual Studio's clang, MSVC
compatible) instead of MSVC's `cl`.

## 1. Install

On a Windows 10/11 x64 PC:

- **Visual Studio 2022** (Community is fine) with the workload "Desktop
  development with C++" and these individual components:
  - C++ Clang Compiler for Windows
  - C++ CMake tools for Windows (provides CMake and Ninja)
  - Windows 11 SDK (10.0.22000.0 or newer)
- **Python 3** 64-bit from python.org; tick "Add python.exe to PATH". Then:

      python -m pip install meson mako pyyaml

- **Git for Windows.** Before cloning, stop Git from changing line endings,
  or the patches won't apply:

      git config --global core.autocrlf false

## 2. Get the source

    git clone https://github.com/second-save/tengai-makyou-ziria-recomp.git ziria
    cd ziria
    git submodule update --init --recursive
    git -C thirdparty/XeniOS apply ../../patches/xenios.patch
    git -C thirdparty/XenonRecomp apply ../../patches/xenonrecomp.patch

## 3. Add the recompiled game code

`recomp/ppc/` is generated from the game's `default.xex` and is not in the repo
(it must never be pushed). Copy it over from the Mac where it was generated:
the whole folder, into `ziria\recomp\ppc\` (about 120 files, 94 MB). It is
plain C++, the same on every platform.

To generate it on Windows instead, build XenonRecomp (`thirdparty/XenonRecomp`,
with clang-cl) and follow the "regenerating code" recipe in NOTES.md.

## 4. Build

Open **"x64 Native Tools Command Prompt for VS 2022"** from the Start menu (it
puts clang-cl and Ninja on PATH), then:

    cd ziria\thirdparty\XeniOS
    xb slang
    cmake -S . -B build -G "Ninja Multi-Config" ^
      -DCMAKE_C_COMPILER=clang-cl -DCMAKE_CXX_COMPILER=clang-cl ^
      -DXENIA_RECOMP_DIR=%CD%/../../recomp/xenia
    xb build --config=release --target=xenia-app --disable-lto

The first `cmake` line chooses clang-cl and adds the game code; `xb build`
keeps both settings. `--disable-lto` turns off link-time optimization, which
is very slow on the 94 MB of game code. The first build takes a long time.

The result is `build\bin\Windows\Release\xenia_edge.exe`.

If clang-cl fails to compile XeniOS's own code (it is normally built with
MSVC), the fallback is to build XeniOS with MSVC and compile only
`recomp/xenia` with clang-cl as a separate library. That needs changes to
`recomp/xenia/CMakeLists.txt`; send the errors first.

## 5. Try it

Put the three translation files next to `xenia_edge.exe` (they are built on
the Mac by `tools/release.sh`, or taken from the `-patch` release zip):
`ziria_en.bin`, `ziria_tex.bin`, `ziria_subs.tsv`. Then run:

    xenia_edge.exe --fullscreen=true --enable_early_precompilation=false

It should show the file picker. Choose the game's `default.xex` or `.iso`,
and it starts.

Things to check:
- The title screen and text are in English (the translation files load).
- The opening movie has subtitles: run with `set ZIRIA_MOVIE=19` first.
- Battles: the Linux build hung on Intel graphics in battle until the box fix (NOTES.md). Windows
  uses Direct3D 12 instead, so it may not, but try a few fights.

If the game shows no picture and stops responding, the memory address fix in
`recomp/src/xenia_overrides.h` (`PPC_HOST_PTR`, the `_WIN32` case) is the
first thing to look at.

If the Direct3D 12 runtime is too old, see the Agility SDK note in
`thirdparty/XeniOS/docs/building.md` (copy `D3D12Core.dll` into a `D3D12\`
folder next to the exe).

## 6. MSI Claw

The Claw is a Windows PC with Intel Arc graphics and a built-in Xbox-style
pad, so the same build runs on it. Settings to start with (command line or
XeniOS's config file): `--fullscreen=true --gpu=d3d12`, and keep the
resolution scale at 1x. Then compare speed and battery in the Claw's 17 W and
30 W modes, and check that suspend and resume mid-game works.

## Packaging (not done yet)

`tools/release.sh` does not pack a Windows zip yet. A release would hold
`xenia_edge.exe` (with any DLLs next to it), the three translation files, a
README based on `docs/release-readme.txt`, and a `.bat` that starts it with
`--fullscreen=true`.
