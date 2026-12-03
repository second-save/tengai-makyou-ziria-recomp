Tengai Makyou Ziria: Haruka naru Jipang - English translation, @VERSION@ (Linux, EXPERIMENTAL)
==========================================================================================

A fan translation of Hudson's 2006 Xbox 360 remake of Tengai Makyou Ziria,
which was released only in Japan. This is a BETA, and the Linux build is
EXPERIMENTAL: this build has only been started in a test system (it boots and
plays the opening logos), and an earlier Linux build ran on one Batocera PC
(Intel UHD graphics) with the two known problems listed below. Reports from
real PCs, with your distribution and graphics card, are very welcome.

Build @COMMIT@.

This download contains no game data. You need your own copy of the game.


What you need
-------------
- A 64-bit x86 PC with a desktop Linux: glibc 2.35 or newer (Ubuntu 22.04,
  Fedora 36, SteamOS 3 and later are fine), X11 or XWayland, a Vulkan driver,
  and the GTK 3 libraries (installed on any desktop; on a minimal system,
  install libgtk-3-0 or gtk3).
- Your own dump of the Japanese Xbox 360 disc: either a disc image (.iso)
  or the disc extracted to a folder (the folder holding default.xex, Data,
  Data_2 and Data_3). The game's default.xex must have this SHA-1
  (check it with: sha1sum default.xex):

      @XEX_SHA1@

  Any other default.xex will not work.


Installing
----------
1. Unpack the archive anywhere:
       tar xzf ziria-en-@VERSION@-linux-x86_64.tar.gz
2. Start the game:
       cd Ziria && ./ziria.sh
3. The first time, it asks for your game: choose your disc image (.iso), or
   the default.xex inside your game folder. It checks that it is the right
   game, remembers it and starts. Later starts go straight to the game.
   (Instead, you can put your extracted game folder next to ziria.sh, named
   "game", or give the path: ./ziria.sh /path/to/default.xex)

The translation files (ziria_en.bin, ziria_tex.bin, ziria_subs.tsv) are
already inside, in Ziria/usr/bin. Your game files are only read, never
changed. To choose another game copy, delete
~/.local/share/Xenia/ziria_game.txt. A log is written to Ziria/ziria.log.

The launcher runs this game only: it refuses to open anything else.


Controls
--------
An Xbox-style controller is the tested way to play.


Saves
-----
Saves are kept in ~/.local/share/Xenia, not in the game folder.


Known issues
------------
- Linux only: on Batocera the game froze at the second logo movie with
  sound on. If that happens, start it without sound:
       ./ziria.sh "" --apu=nop
- Linux only: on Intel UHD (Mesa) graphics the game stopped responding right
  after an enemy dies in battle. This is in the emulator's Vulkan path and is
  not fixed. Other graphics cards have not been tried.
- Town signs: each town's name sign appears only the first time you enter
  that town (the game does this). With a save from before the patch, you
  won't see the English signs for towns you've already visited.
- A few packed menu fields use short forms.
- Only the first two provinces have been play tested.


Credits
-------
Translation and engine work: Second Save.
Built on XeniOS (Xenia), XenonRecomp and the Xenia project.
Tengai Makyou Ziria is (C) 2006 Hudson Soft / Red Entertainment. This is an unofficial
fan work: please buy the game.
