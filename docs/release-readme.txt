Tengai Makyou Ziria: Haruka naru Jipang - English translation, @VERSION@
==========================================================================

A fan translation of Hudson's 2006 Xbox 360 remake of Tengai Makyou Ziria,
which was released only in Japan. This is a BETA. The whole script, the menus
and the in-game graphics text are translated, but play testing has only gone
as far as the second province (Tsuchiura, Itako, Kashima). Please report
anything that looks wrong, with a screenshot.

Build @COMMIT@.

This download contains no game data. You need your own copy of the game.


What you need
-------------
- A Mac with Apple Silicon (M1 or later) and a recent macOS.
- Your own dump of the Japanese Xbox 360 disc: either a disc image (.iso)
  or the disc extracted to a folder (the folder holding default.xex, Data,
  Data_2 and Data_3). The game's default.xex must have this SHA-1 (for a
  folder, check it in Terminal: shasum default.xex):

      @XEX_SHA1@

  Any other default.xex will not work with the macOS app.


What's in the zips
------------------
ziria-en-@VERSION@-macos.zip
    Ziria EN.app   A launcher: the XeniOS emulator with the game's code built
                   in and the translation inside. It contains no game files:
                   it asks for your own copy of the game.
    README.txt     This file.

ziria-en-@VERSION@-patch.zip
    patch/         The translation files only, for people who build the app
                   themselves from the source repository.

The translation files:
    ziria_en.bin     All game text: script, menus, items and so on.
    ziria_tex.bin    Graphics: menu headers, maps, town signs and so on.
    ziria_subs.tsv   English subtitles for the story movies.
    SHA1SUMS         Checksums of the three files.

These files are NOT a patch for a real Xbox 360 or for stock Xenia. They only
work with the app above, which already carries them: you only need them if you
build the app yourself (put them in the game folder, next to default.xex).


Installing (macOS)
------------------
1. Move "Ziria EN.app" to your Applications folder (or anywhere you like).
2. The app is not notarized by Apple, so macOS blocks it the first time.
   Right-click it, choose Open, then Open again. If macOS says the app
   "is damaged", run this once in Terminal:
       xattr -dr com.apple.quarantine "/Applications/Ziria EN.app"
3. The first time, the app asks for your game: choose your disc image (.iso),
   or the default.xex inside your game folder. It checks that it is the right
   game, remembers it and starts the game. Later starts go straight to the
   game.

Your game files are only read, never changed. If you move the game, the app
asks for it again. To choose another one, delete
~/.local/share/Xenia/ziria_game.txt.

The app runs this game only: it refuses to open anything else.


Controls
--------
An Xbox controller works. On the keyboard (keys by position on a US layout):
    WASD        move (stick / d-pad)
    arrow keys  camera
    the key right of L     A (confirm)
    the key after that     B (cancel)
    X           START (menu, skips movies)
    Z           BACK
    L           X button
    P           Y button
Keys can be changed with the keybind_* lines in
~/.local/share/Xenia/xenia-edge.config.toml.


Saves
-----
Saves are kept by the app in ~/.local/share/Xenia (XeniOS's usual place),
not in the game folder. Japanese-version saves made in XeniOS keep working.


Known issues
------------
- Town signs: each town's name sign appears only the first time you enter
  that town (the game does this). With a save from before the patch, you
  won't see the English signs for towns you've already visited.
- A few packed menu fields (a scroll name before its cost, tactics labels)
  use short forms because the game leaves only a few character cells there.
- Some labels still overlap: the counters on the Arts "Register" screen and
  a few place names on the province map.
- Only the first two provinces have been play tested. Later areas may have
  text that overlaps or overflows a window; please send screenshots.
- Story movie subtitles have been timed but most have not been watched in
  the game yet.


Credits
-------
Translation and engine work: Second Save.
Built on XeniOS (Xenia), XenonRecomp and the Xenia project.
Tengai Makyou Ziria is (C) 2006 Hudson Soft / Red Entertainment. This is an unofficial
fan work: please buy the game.
