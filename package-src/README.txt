MINI GOLF - Datafrog SF3500 port
================================

THE GAME
  Mini Golf (Mini Golf Adventure) is by Natomic Studios, graphics and design by Jake, a freeware
  Windows game from 2002. All credit for it is theirs. This port is an unofficial tribute to their
  game, made so that more people can enjoy it on a handheld. It is not affiliated with or endorsed
  by them.
  The game is NOT included here. The port is a new program that reads the original files.

SETTING UP
  1. Download the game from  https://www.caiman.us/scripts/fw/f325.html
  2. Copy the download (minigolf.zip, or the minigolf.exe inside it), as it is, into
     roms/ports/minigolf/gamedata/
     (golf.exe from an installed copy works too.)
  3. Start "Mini Golf" and choose Play.
  Nothing is installed or unpacked on the card: the port reads the files inside the download.

THE GAME IN ONE LINE
  Ten holes. Aim, set the power and hit. Collect the coins for bonus points. Finish the whole course
  in 59 strokes or fewer: one more and the round is over.

  The game's own title screen offers "Lets go!", a tutorial and Quit. Play the tutorial first.

CONTROLS
  Left / Right ... aim (hold the button)
  Up / Down ...... more / less power
  L1 / R1 ........ less / more power, a little at a time
  A .............. hit the ball; choose; next line of the tutorial   (B does the same)
  START .......... on the course: the pause menu
  SELECT + START ... hold half a second to leave at once

THE PAUSE MENU
  Press START during a hole or the tutorial. The game stands still.
  Resume Play ......... carry on exactly where you were (START or B does the same)
  Options ............. sound effects, music and volume (kept in config.txt)
  Exit to Main Menu ... back to the game's own title screen. The round in progress is given up.

THE OPENING MENU
  Play ......... start the game
  High Scores .. the best ten, kept on the card (the original's online scoreboard is gone).
                 Under the list: Back, and Reset scores (Left/Right to choose, A to select; X or Y also asks).
                 It always asks first: A resets, B keeps the table.
  Options ...... sound effects, music and volume
  Exit ......... back to the handheld's menu

HIGH SCORES
  Your score is worked out by the game: fewer strokes and more bonus coins give more points.
  When you finish the course and your score is among the best ten, you are asked for a name:
  Up/Down change the letter, Right or A moves on, Left or B goes back, START finishes. The table
  is kept in roms/ports/minigolf/save/scores.txt.

MUSIC
  The original plays MIDI files. The port plays them with soundfont.sf2 (TimGM6mb). You can put
  another General MIDI SoundFont in its place under the same name; small ones work best on this
  handheld.

PROBLEMS
  roms/ports/minigolf/log.txt records the last run. If the game cannot be found, the port says so
  on the screen.

LICENCE
  The port's code is under the GNU General Public License, version 3 or later (licenses/).
  That covers the port only, not the game. See NOTICE.md.
