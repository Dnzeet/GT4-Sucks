# The R-Spec Menu and its pages as the game's own menus

The app's own pages (the R-Spec Menu, Settings and what they open) drawn with Gran Turismo 4's own menu widgets, from the
player's disc: its pictures, fonts and sounds, its page changes and its dialogs. The online lobby (`lobby-pages.md`), the
dialogs and the leaderboard are done the same way.

Nothing of the disc is in this repository. The layout and the script are ours (`src/gt4r/menu/projects/rspec`), and name
pictures that are loaded from the disc when a page opens.

## How it works

- Every one of these pages is already made of the same rows (`PageRows`, `src/gt4r/app/page.h`): actions, choices, sliders,
  information and headings, built anew each frame. One native page shows any such list. The options, their values, what
  they do and their `config.ini` keys stay where they are, in the screens; only the drawing and the input change.
- `src/gt4r/menu/rspec_page.*` gives the menu runtime the project's files. `src/gt4r/app/rspec_face.*` runs it: one runtime for
  the whole R-Spec Menu, kept while any of its pages is open, so going from one to the next is a page change of the game's.
- The script (`rspec.ad`) keeps nothing: it reads a view (`main::lobby`, as the lobby's does) and says what the player did.

The project has two pages:

| Page | From the disc's | Used for |
| --- | --- | --- |
| Menu | Options' first page: tiles in groups, the exit sign | the R-Spec Menu |
| Rows | an Options window: title bar, striped rows, pull-down lists, sliders | everything else |

Rows has, from the top: the title, a line of tabs where the page has some, the window with its rows (ten are seen, the rest
scroll), a line of button hints, and the game's line of help.

| Row | Looks like | Pad and keyboard | Mouse and touch |
| --- | --- | --- | --- |
| Choice | pull-down button | Left / Right change it, Cross opens its list | one press opens the list, one chooses |
| Slider | bar with the yellow pinch | Left / Right | drag, or press a place |
| Action | plain row with an arrow | Cross; Square for its second action | press |
| Information | plain row | can be moved over, to read it all in the help line | |
| Heading | dark band | passed over | |

L1 / R1 change the tab, Triangle and Circle go back.

## When the old pages are used

- No disc is open: the first setup page needs no disc and stays as it was.
- The disc is not Spec II, or its pictures cannot be loaded, or the script stops at an error (the reason is in the log).
- `GT4R_RSPEC_PAGES=0`: always, to compare the two.

## Pages

| Page | Now | Notes |
| --- | --- | --- |
| R-Spec Menu | tiles | |
| Settings, six tabs and their pages (benchmark results, song list, a camera, a mod, a track's times) | rows | |
| Controls | rows | the live bars become a row |
| Saved games, Resume race, Developer tools, Car wheel texture choice | rows | |
| Save editor, Car database, Quick race, Event creator | rows | |
| Questions and notices | dialog | native before this |
| Setup without a disc | old | there is nothing to draw it from |
| File browser | old | it opens before a disc is chosen |
| Touch controls' layout, camera editor, a controller's on-screen keyboard, model viewer, menu viewer, asset browser | old | tools that draw over a scene |

## Checklist

Each entry has to be there, change the same key and do the same thing as on the old page. The screens build one list of rows
for both looks, so a row's key and action are the same code. Checked on 2026-12-26 by pictures of the old and the new pages
on a Spec II v1.10 disc (Linux): `[x]` seen on both, `[ ]` not seen here, with the reason.

- [x] The R-Spec Menu, except Resume race (no suspended race in the test saves) and iOS
- [x] Settings: Display, Audio, Controls, Views & replays, Disc & saves, Mods and Leaderboard, each row
- [ ] Settings' rows of Android, Windows and VR headsets; a camera's, a song list's and an installed mod's own pages; the
  leaderboard's times (no server in the test)
- [x] Controls: the rows, the live inputs, a button's capture opening
- [x] Saved games, Save editor (a car added and saved), Car database, Quick race (into a race and back), Event creator
- [x] Developer tools, Car wheel texture choice
- [ ] Resume race, a controller's on-screen keyboard: not opened in the test
- [x] The old pages with `GT4R_RSPEC_PAGES=0`; 4:3, 16:9 and 21:9 pictures

### R-Spec Menu
Opened from the title's R-Spec Settings (right above Options), the R-Spec button or Select.
Play; Resume race (with a suspended race); Quick race; Event creator; Online battle (a disc that has it); Saved games; Save
editor; Car database; Discs; Settings; Controls (the device in use); Mods (how many); Developer tools; Exit Game, the red sign (not on iOS); Go Back, the green sign, to the title or the map the menu was opened from; the
version; the disc's name; how to come back here from the game; the disc's problem; the last error.

### Settings
- **Display**: Screen; Aspect ratio; Two-player split; Game menus; Stretch images to 16:9; VSync; Frame rate; Thermal control
  (Android); Frame rate counter; Gamma (Square: unchanged); Performance benchmark and its results; Anti-aliasing; Anisotropic
  filtering; Texture compression; 3D resolution; Dynamic resolution; Tire smoke quality; Car reflection method; Scenery draw
  order; Weather effects; Cars and prizes in menus; Menu car reflections; Car detail in races; Generate LODs for mod cars; Draw
  distance in races; Showroom wheels in races; Lighting & shading; Ray tracing; Tire spray & dust; Loading pages; 3D renderer;
  Graphics driver; the VR headset's rows (a headset's build).
- **Audio**: Output device; Music volume; Effects volume; Sounds behind you; Sample interpolation; Sounds at once; Race songs;
  Next race starts with; Music folder; Open the music folder; Allow music access; Songs; Your songs' list; Song on the race's
  pause.
- **Controls**: both players' controls; Another window in front; Xbox controllers (Windows); the touch rows; what is connected.
- **Views & replays**: Views; In-car camera; Your cameras (New, Import, Export all; a camera's Name, Status, Edit the view,
  Order, Move earlier, Move later, Duplicate, Export, Delete); GT4 photo pause; Heat haze; Vignette; Motion blur; Depth of field.
- **Disc & saves**: Disc; Its files; The image; Open a disc image; Discs opened before; Save folder and Open; Saved games;
  Internet server; Online scoreboard; Updates; Discord; Starts in; Data folder; Screenshots; the logs; Settings file; About.
- **Mods**: Install a mod; Mods folder; Texture packs; Save the game's textures; Add a PCSX2 texture pack; the mods; a mod's In
  the game, For the discs, Move up, Move down, Its folder, Remove, Holds, By, its description, errors, makers, cars, events and
  liveries.
- **Leaderboard**: no tab any more, the title's Leaderboards and Disc & saves' See the times open the game's own board. Where that
  cannot be shown the tab is there: Cars; the tracks; a track's times; names; the web page.
- Over every page: a dropped mod is installed; the progress of an installation and of saving textures; messages; questions.

### Other pages
Controls, Saved games, Resume race, Save editor, Car database, Quick race, Event creator, Developer tools: the rows their
screens build. Those screens still build them; what is checked is that none is lost and that each does what it did.
