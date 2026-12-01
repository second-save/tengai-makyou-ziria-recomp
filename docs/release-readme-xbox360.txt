Tengai Makyou Ziria: Haruka naru Jipang - English, Xbox 360 preview, @VERSION@
=============================================================================

An early preview of the fan translation for the game on its own: a modded
Xbox 360 (RGH/JTAG) or ordinary Xenia, without the macOS app. Build @COMMIT@.

What it translates: the story and NPC dialogue (about 11,000 lines).
What stays Japanese for now: speaker name plates, innkeeper and shop
greetings, menus, item names, battle text, graphics and movie subtitles.
English is drawn in the game's own full-width letters, one letter a cell, so
it looks spaced out and needs more pages than the Japanese. All of that
needs changes to the game's executable, which come later.

Tested in Xenia (Kashima Shrine inn). Not yet tested on a real console.

This download contains no game data: the patcher rewrites your own copy.


What you need
-------------
- Your own copy of the Japanese disc, extracted to a folder (default.xex,
  Data, Data_2, Data_3).
- Python 3 (python.org; on macOS and Linux it is usually installed).
- About 2.5 GB of free space.


Patching
--------
1. Open a terminal in the folder holding this README and run:

       python3 apply/x360_script.py build "PATH/TO/GAME" apply/en.tsv out

   It writes out/Data_2: a full copy of the game's Data_2 folder with the
   English scripts (map.hed and every .zmp). It refuses a Data_2 that is
   already patched.
2. Keep your original Data_2 somewhere safe, then replace the game's
   Data_2 with out/Data_2.
3. Console: copy the patched game folder to the console's hard drive as
   usual for an extracted game. Xenia: open default.xex.

The game keeps a copy of the scripts it has loaded in its cache partition.
If you played the Japanese version on the same console or Xenia install,
clear the cache first (Xenia: delete the "cache" folder next to the
"content" folder; console: Settings > System > Memory > hard drive > Y),
or old Japanese scripts may be shown.

To undo, put the original Data_2 back.


Credits
-------
Translation and engine work: Second Save.
Tengai Makyou Ziria is (C) 2006 Hudson Soft / Red Entertainment. This is an
unofficial fan work: please buy the game.
