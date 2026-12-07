# Tengai Makyou Ziria: Haruka naru Jipang (Xbox 360, 2006) — static recompilation + English translation

A Second Save project. Goal: a native macOS port of Hudson's Japan-only Xbox 360
remake of *Tengai Makyou Ziria* by static recompilation, then an English
translation.

**This repository contains no game data.** You need your own copy of the game.

![English dialogue typing out at the Kashima Shrine inn](docs/media/dialogue.gif)

| | |
|---|---|
| ![Title menu](docs/media/title.jpg) | ![Save list](docs/media/save-list.jpg) |
| ![Innkeeper dialogue](docs/media/dialogue.jpg) | ![Inn menu](docs/media/inn-menu.jpg) |
| ![Battle command ring](docs/media/battle.jpg) | ![Battle item list](docs/media/battle-items.jpg) |

![Battle tutorial page](docs/media/tutorial.jpg)

## Download

Get the beta from the [Releases](../../releases) page:
- `ziria-en-beta2-macos.zip`: the app for Apple Silicon Macs. It asks for
  your game (the `.iso` or the `default.xex` in your game folder).
- `ziria-en-beta2-patch.zip`: the patch files alone.
- `ziria-en-beta2-linux-x86_64.tar.gz`: experimental, for 64-bit x86 Linux
  PCs. Same launcher as the Mac app; see its README for the known problems.
- `ziria-en-beta2-xbox360-preview.zip`: dialogue only, for a modded Xbox 360
  or stock Xenia.

Each zip has a README with what you need and the known issues.

## Status

Beta. The game runs on macOS through XeniOS with the recompiled code, and the
whole script, the menus and the graphics text are in English (added at
runtime). Play testing has reached the second province. An Xbox 360 / stock
Xenia preview translates the dialogue in the game's own script files.
See `NOTES.md` for findings.

## Release

    tools/release.sh beta1

Builds the patch files from `text/`, runs the checks, and writes three zips to
`release/`: the macOS app with the patch files, the patch files alone, and
the Xbox 360 script patcher (`tools/x360_script.py`). The players' READMEs are
`docs/release-readme.txt` and `docs/release-readme-xbox360.txt`.

## Building

The two submodules are upstream projects with local changes, kept as patches
here (`patches/`): apply them after cloning.

    git submodule update --init
    git -C thirdparty/XeniOS apply ../../patches/xenios.patch
    git -C thirdparty/XenonRecomp apply ../../patches/xenonrecomp.patch

After changing either submodule, refresh its patch:
`git -C thirdparty/XeniOS diff -- . ':(exclude)third_party/FidelityFX-FSR' > patches/xenios.patch`
(and `git -C thirdparty/XenonRecomp diff > patches/xenonrecomp.patch`).
Build XeniOS with `PATH=../.venv/bin:$PATH DEVELOPER_DIR=/Applications/Xcode.app/Contents/Developer
cmake --build build --config Release` (see NOTES.md; the venv holds meson,
mako and pyyaml for the Mesa step).
Windows: see `docs/building-windows.md` (not tried yet).
