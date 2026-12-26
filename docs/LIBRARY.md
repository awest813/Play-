# The desktop library

The first page of the desktop app's window shows the games found on this
computer. **File > Game Library** (Ctrl+L) opens it at any time; a game that is
loaded waits, paused, and **Return to Game** goes back to it. For the mobile
apps, see [MOBILE_UI.md](MOBILE_UI.md).

## Using it

- **Add Games** adds a folder, with those inside of it, or single files. Both
  can also be dropped on the window. Folders are remembered: **Refresh** looks
  in them again, then for missing titles and covers. **Add Games > Folders**
  lists them and can remove them.
- The search looks at the title, the serial number and the file's name
  (Ctrl+F to go there, Escape to clear it). Enter, or a double-click, plays the
  selected game.
- The panel on the right is about the selected game. **Continue from Slot**
  starts it and loads the save state that was made last. While that game is
  loaded, the buttons say **Return to Game** and **Load Slot**.
- **Remove from Library** (Delete) leaves the file alone. A refresh doesn't
  bring the game back; adding or playing it does.
- A game without a cover gets one made from its title. **More > Choose a
  Cover...** uses a picture of yours; downloads don't replace it.

With a game controller that Play knows the layout of (names as on an Xbox and
a PlayStation controller):

| Control | Does |
|---|---|
| D-pad, left stick | Moves around |
| A, Cross | Plays the game |
| X, Square | Continues from the last save state |
| Y, Triangle | Opens the game's menu |
| B, Circle | Closes the menu, or returns to the paused game |
| LB and RB, L1 and R1 | Changes the kind of games shown |
| Middle button (Xbox, PS) | Switches between the game and the library, if the system doesn't keep it for itself |

The library's questions can be answered with it too. Settings and choosing
files need a mouse or a keyboard.

## In the code

`Source/ui_qt/Library` has:

- `LibraryView`: the page. It scans on another thread, one job at a time, with
  the functions the mobile apps use (`ui_shared/BootablesProcesses.h`), and
  tells `MainWindow` what to boot through signals.
- `LibraryModel`, `LibraryProxyModel`: the games, their order and the filter.
- `LibraryDelegate`: draws a game. `LibraryDetails`: the panel; it reads the
  game's file and its save states on another thread.
- `CoverCache`: reads covers from the `covers` folder when they're first shown.
  Those the user chose are in `covers/custom`, named by the serial number, or
  by a hash of the file's path.
- `LibraryGamepad`: makes key presses from what `CInputProviderSDL3` signals,
  which tells what each control does in a menu.
- `LibraryFolders`: what is kept in the preferences, `ui.library.folders` and
  `ui.library.removed`. Paths are percent-encoded, separated by semicolons.
- `LibraryTheme`: the colors, the same as the web player's. Dialogs keep the
  system's look: they're children of the window, since they'd get this page's
  colors as its children.

`Tests/LibraryTests.cpp` covers these without a display.
