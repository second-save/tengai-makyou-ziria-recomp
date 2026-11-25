# Tengai Makyou Ziria: Haruka naru Jipang (Xbox 360, 2006) — static recompilation + English translation

A Second Save project. Goal: a native macOS port of Hudson's Japan-only Xbox 360
remake of *Tengai Makyou Ziria* by static recompilation, then an English
translation.

**This repository contains no game data.** You need your own copy of the game.

## Status

Early reverse engineering. Nothing is playable yet. See `NOTES.md` for findings
and `docs/` for the variable-width font design.

## Building

The two submodules are upstream projects with local changes, kept as patches
here (`patches/`): apply them after cloning.

    git submodule update --init
    git -C thirdparty/XeniOS apply ../../patches/xenios.patch
    git -C thirdparty/XenonRecomp apply ../../patches/xenonrecomp.patch

After changing either submodule, refresh its patch:
`git -C thirdparty/XeniOS diff -- . ':(exclude)third_party/FidelityFX-FSR' > patches/xenios.patch`
(and `git -C thirdparty/XenonRecomp diff > patches/xenonrecomp.patch`).
Build XeniOS with `DEVELOPER_DIR=/Applications/Xcode.app/Contents/Developer
cmake --build build --config Release` (see NOTES.md).
