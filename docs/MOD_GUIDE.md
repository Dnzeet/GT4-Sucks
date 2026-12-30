# Making track and car mods: complete examples

Four mods you can copy, from the easiest to the hardest. Each one is shown in full: every folder, every file, every line.
Three are in this repository, ready to use, in [docs/examples](examples).

| Example | What you need | Files |
|---|---|---|
| [1. A track made from the disc's tracks](#1-a-track-made-from-the-discs-tracks) | a text editor | [example-track](examples/example-track) |
| [2. A track with your own course file](#2-a-track-with-your-own-course-file) | a course file you made or converted | written out below |
| [3. A car with a body from the disc](#3-a-car-with-a-body-from-the-disc) | a text editor | [example-car](examples/example-car) |
| [4. A car with your own 3D model](#4-a-car-with-your-own-3d-model) | a 3D model (`.glb`) | [example-car-body](examples/example-car-body) |

They need **GT4 R-Spec 1.2.0-rc1 or newer**. Every setting there is, and mods of other kinds (sounds, wheels, liveries,
makers, events, HUDs), are in the full reference, [MODDING.md](MODDING.md).

---

## The basics

**A mod is a folder with a `mod.ini` in it.** What it adds goes in folders with fixed names:

```text
my_mod/
  mod.ini          <- the mod's name, version and author
  cars/            <- one .ini for each car
  courses/         <- one .ini for each track
  files/crs/       <- course files of your own
  models/          <- your 3D models
  pictures/        <- your pictures (any name will do: the .ini files say where they are)
```

**To install it:** in the game, open **R-Spec Menu > Mods > Install a mod** and choose the `.zip`. While you are still
working on it, copy the folder itself into `mods` in the game's data folder (**Mods folder** on the same page shows where
that is) and restart the game after each change.

**To share it:** zip the folder, so that the `.zip` holds `my_mod/` with `mod.ini` inside. Do not put a `.zip` inside
another `.zip`: the game cannot install that.

**Rules for every mod**

- The name of a track's `.ini` file, and a car's `label`, are how the game knows it. Use only `a-z`, `0-9` and `_`, start
  with something of your own (`yourname_spa`), and **never change it after you have shared the mod**. Saves and online
  lobbies go by it.
- Everything after a `;` is a note for people. The game skips it.
- Pictures are PNG files inside the mod's folder, written like `pictures/photo.png`. Do not use `..`, `\` or `C:\...`.
- When you change the mod, raise `version` in `mod.ini`.
- Only share what you may share. Files copied from a game's disc are for your own use. Credit whoever made a model.

---

## 1. A track made from the disc's tracks

This is a "recipe": it starts from a track on the disc and swaps parts of it. There is no 3D work, and the mod is tiny because
the player's own disc supplies the track. This one puts Autumn Ring in a thunderstorm.

```text
example-track/
  mod.ini
  courses/
    example_storm.ini
    r_example_storm.ini
  pictures/
    photo.png
    logo.png
    thumb.png
```

**`mod.ini`**

```ini
[mod]
name = Example Track
version = 1.0
author = Your name
description = Autumn Ring in a storm, forward and reverse. An example track mod.
```

**`courses/example_storm.ini`**

```ini
; The file's name (example_storm) is the track's id. Never rename it once you have shared the mod.
[course]
name = Autumn Ring Storm
short_name = Autumn Storm    ; under the picture in Arcade, about 14 letters
category = road              ; circuit = World Circuits, road = Original Circuits, city, dirt
description = Autumn Ring under black clouds, with standing water all the way round.
cars = 6
base = autumn                ; start from this track of the disc

[parts]                      ; taken from other tracks
sky = tsukuba_wet
environment = tsukuba_wet

[conditions]
road = wet                   ; wet or dry
like = tsukuba_wet           ; copy that track's wet look

[weather]
rain = heavy                 ; off, light, heavy, or 0 to 1
lightning = on
darkness = 0.35              ; 0 to 1

[pictures]                   ; PNG files inside this mod
photo = pictures/photo.png
logo = pictures/logo.png
thumb = pictures/thumb.png
; map is left out: the game draws it from the track itself
```

**`courses/r_example_storm.ini`**: the same track the other way round. Leave this file out if you do not want a reverse version.

```ini
; r_ and the forward track's id: Arcade and GT Mode then ask for the direction. It uses the forward track's pictures.
[course]
name = Autumn Ring Storm Reverse
short_name = Autumn Storm    ; under the picture in Arcade, about 14 letters
category = road              ; circuit = World Circuits, road = Original Circuits, city, dirt
description = Autumn Ring under black clouds, with standing water all the way round.
cars = 6
base = r_autumn              ; start from this track of the disc

[parts]                      ; taken from other tracks
sky = tsukuba_wet
environment = tsukuba_wet

[conditions]
road = wet                   ; wet or dry
like = tsukuba_wet           ; copy that track's wet look

[weather]
rain = heavy                 ; off, light, heavy, or 0 to 1
lightning = on
darkness = 0.35              ; 0 to 1
```

### What to change

| Line | What it does |
|---|---|
| `name` | the full name, shown in lists |
| `short_name` | the label under the picture in Arcade. Keep it to about 14 letters, or it is cut off |
| `category` | which page it is on, in Arcade and GT Mode (see below) |
| `description` | the text on GT Mode's course page |
| `cars` | the most cars in a race, 1 to 6. It needs at least 2 to be in Arcade and online |
| `base` | the track you start from, by its label on the disc |
| `[parts]` | what comes from other tracks: `sky`, `environment` (light, fog and sun), `scenery`, `backdrop`, `road` and more |
| `[conditions] road` | `wet` or `dry`: changes the grip |
| `[weather]` | rain, lightning and darkness you see and hear. It does not change the grip |

**`category`** is one of four words. Any other word is ignored:

| Word | Page | Use it for |
|---|---|---|
| `circuit` | World Circuits | real race tracks: Spa, Monza, Bathurst |
| `road` | Original Circuits | made-up tracks, like Trial Mountain. It does **not** mean "real road" |
| `city` | City Courses | street tracks |
| `dirt` | Dirt & Snow | rally, dirt and snow tracks |

Without `category`, the track goes on the page of its `base`. That is why many converted tracks turn up in Original
Circuits.

### `base`: what the track starts from

`base` tells the game which track to build yours from. Everything you do not replace in `[parts]` is that track's: the road,
scenery, sky and computer drivers. It also gives your track the base's photo, page (`category`), surface and number of cars, unless you
set your own.

| You write | You get |
|---|---|
| `base = autumn` and nothing else | an exact copy of Autumn Ring under your name |
| `base = autumn` with `[parts]` | Autumn Ring with those parts swapped |
| no `base`, and a file in `files/crs/` | your own track ([example 2](#2-a-track-with-your-own-course-file)) |
| `base = autumn` **and** a file in `files/crs/` | **an error: the track does not load.** Use one or the other |

A part can also be a file of your mod, for a track that is partly your own:

```ini
[course]
name = My Forest Road
base = autumn                    ; whatever is not listed below comes from here

[parts]
scenery = parts/my_track.glb     ; your files, made with gt4tool course-glb and Blender
road = parts/my_track.glb        ; its computer drivers are in parts/my_track.glb.ad
sky = midfield                   ; or a track of the disc
```

`base` must be spelled exactly like the disc's label. If the disc has no such track, the game leaves yours out.

**Some labels to use as `base`:** `autumn`, `trialmt`, `midfield`, `tsukuba`, `tsukuba_wet`, `suzuka`. A label with `r_` in
front is the reverse, where the disc has one (`r_autumn`, `r_trialmt`, `r_midfield`).
`gt4tool db <your disc> courses` lists them all ([the tools](#checking-your-mod)).

### The pictures

All of them are optional.

| Line | Size | Left out |
|---|---|---|
| `photo` | 640 x 448 or larger, the same shape | the base track's photo, so yours looks like a different track |
| `logo` | shown up to 170 x 60, see-through background | the name in the game's font |
| `map` | square, see-through background | drawn from the track itself, which usually looks right |
| `thumb` | 88 x 44 | the middle of the photo |

---

## 2. A track with your own course file

Use this when you have a finished GT4 course file: one made in Blender, or converted from another game. The course file and the
computer drivers' file go in `files/crs/`, with **the same name as the `.ini`**:

```text
bathurst_track/
  mod.ini
  courses/
    yourname_bathurst.ini
  files/
    crs/
      yourname_bathurst          <- the course file (no extension)
      yourname_bathurst.ad       <- the computer drivers' file
  pictures/
    photo.png
    logo.png
    map.png
    thumb.png
```

**`mod.ini`**

```ini
[mod]
name = Bathurst
version = 1.0
author = Your name
description = Mount Panorama for GT4 R-Spec.
```

**`courses/yourname_bathurst.ini`**

```ini
[course]
name = Bathurst (Mount Panorama)
short_name = Bathurst
category = circuit
description = A fast, narrow road over the mountain.
surface = tarmac             ; tarmac, dirt or snow
cars = 6
; no base line: the track is the file in files/crs

[pictures]
photo = pictures/photo.png
logo = pictures/logo.png
map = pictures/map.png
thumb = pictures/thumb.png
```

**Already have a working track out?** Keep its `base` line, if it has one, and any `[parts]`, `[conditions]` and `[weather]` sections as they are. Add
`short_name`, `category` and `[pictures]`, raise `version`, and upload it again. Do not rename the `.ini`.

### Making the course file

`gt4tool` turns a track into a Blender file and back:

```bash
gt4tool course-glb game.iso autumn autumn.glb
```

```bash
gt4tool course-import my_track.glb my_mod/files/crs/yourname_track
```

In Blender's glTF export choose **glTF Binary**, and turn on **Custom Properties**, **Attributes**, **Loose Edges** and
**Use Vertex Color: Active**. More in [Editing a course in Blender](MODDING.md#editing-a-course-in-blender).

### Online

A track mod **under 32 MB** (all its files together, before zipping) is sent to the other players in the lobby. Everyone needs
to install a bigger one beforehand, and everyone needs the same version.

---

## 3. A car with a body from the disc

A mod car starts from a car on the disc, its **donor**. You write down only what is different, and everything else stays the
donor's. This example is a tuned Mazda RX-8 and its race version.

```text
example-car/
  mod.ini
  cars/
    example_coupe_26.ini
    example_coupe_race_26.ini
```

**`mod.ini`**

```ini
[mod]
name = Example Car
version = 1.0
author = Your name
description = A tuned RX-8 and its race version. An example car mod with no 3D model.
```

**`cars/example_coupe_26.ini`**

```ini
; A new car with the body of a car on the disc.
[car]
label = example_coupe_26     ; the car's id, the same as this file's name. Never change it once shared
name = Example Coupe '26     ; end with the year
maker = Mazda                ; its dealer sells the car
year = 2026
price = 38500
category = normal            ; normal, racing, tuning or concept
donor = rx8_03               ; required: everything you leave out comes from this car

[body]
weight_kg = 1240
front_weight_pct = 50

[powertrain]
power_ps = 295               ; or power_hp, power_kw, or your own curve
max_rpm = 9200

[drivetrain]
drive = FR                   ; FF, FR, MR, RR or AWD
gears = 3.76 2.27 1.65 1.19 1.00 0.84
final_drive = 4.44

[tires]
size = 225/45R18             ; or front = ... and rear = ...

[parts]
stock = muf_sports, sus_sports, tir_s1    ; fitted when bought
shop = all                                ; the tune shop sells all the donor's parts

[dealer]
for_sale = yes
description = A lighter, sharper coupe with a high-revving engine.
```

**`cars/example_coupe_race_26.ini`**

```ini
; A race version. Because of its name, the dealer shows it as a kit of the car above.
[car]
label = example_coupe_race_26
name = Example Coupe Race Kit '26
maker = Mazda
year = 2026
price = 260000
category = racing
donor = rx8_03

[body]
weight_kg = 1050

[powertrain]
; rpm:Nm pairs, up to 24
curve = 1000:180 2000:235 3000:290 4000:335 5000:360 6000:370 7000:365 8000:350 9000:315 9500:280
max_rpm = 9500

[drivetrain]
drive = FR
gears = 2.90 2.10 1.62 1.30 1.08 0.92
final_drive = 4.10

[parts]
stock = muf_racing, bkt_racing, sus_racing, tir_r3
shop = none

[dealer]
for_sale = yes
description = The coupe stripped for racing.

[opponent]
races = am_sunday_*          ; computer drivers may bring it to these races
```

### What to know

- **Pick a donor close to your car**: the same drive, a similar size and a similar engine. It supplies the sound, the
  suspension and every tuning part. `gt4tool db <your disc> cars` lists the labels.
- **`maker`** must be spelled as the game spells it, or the car goes to its donor's maker. Mercedes-Benz is `Mercedes`. For a maker the game does not have,
  add one with a [`makers/` file](MODDING.md#mod-makers).
- **End `name` with the year**, like `'26`. The garage page cuts the last four characters off a name, so without a year it cuts
  real letters.
- **Body kits**: a car with the same `maker` and `year`, and the same name with `Race Kit` or `Kit B` added, is a kit of the first
  car. The dealer shows one car and lets the buyer choose the kit.
- **Power**: use one of `power_ps`, `power_hp` and `power_kw` to scale the donor's engine, or `curve` for your own. These are the
  figures without the parts in `[parts] stock`, which add to them.
- **A gearbox in `stock`** (`tms_close`, `tms_variable`...) brings its own ratios, and your `gears` line is not used.
- **`shop`** can be `all`, `none` or a list, such as `shop = muf_*, tir_s*, bkt_racing`.
  [All part names](MODDING.md#parts-the-parts-a-car-comes-with-and-can-buy).

---

## 4. A car with your own 3D model

The same kind of file with a `[model]` section. The example's model is a very plain wedge made for this guide: replace it with yours.

```text
example-car-body/
  mod.ini
  cars/
    example_wedge_26.ini
  models/
    example_wedge.glb
  images/
    picture.png
    thumb.png
    logo.png
```

**`mod.ini`**

```ini
[mod]
name = Example Car Body
version = 1.0
author = Your name
description = A simple car with its own 3D model. An example mod.
```

**`cars/example_wedge_26.ini`**

```ini
; A new car with a 3D model of its own.
[car]
label = example_wedge_26
name = Example Wedge '26
maker = Mazda
year = 2026
price = 45000
category = concept
donor = rx8_03
fit_body = no                ; draw the model at the size it was made
driver_side = left

[body]                       ; the real sizes of your model, so the wheels sit in the arches
weight_kg = 1150
length_mm = 4200
width_mm = 1760
height_mm = 1280
wheelbase_mm = 2600
front_track_mm = 1500
rear_track_mm = 1500

[powertrain]
power_ps = 320

[drivetrain]
drive = FR

[tires]
size = 225/45R17

[model]
file = models/example_wedge.glb
exhaust = 0.50 0.27 -2.12, -0.50 0.27 -2.12    ; x y z in metres, one per pipe

[lamps]                      ; the glows, in the model's metres
head = 0.62 0.55 2.12, -0.62 0.55 2.12
tail = 0.62 0.70 -2.12, -0.62 0.70 -2.12

[paints]                     ; use FE, not FF, for the first two digits
Signal Red = #B01217
Ocean Blue = #14408C
Bright Yellow = #FEC800
Pearl White = #E9E9E6

[dealer]
for_sale = yes
picture = images/picture.png
thumb = images/thumb.png
logo = images/logo.png
description = A plain wedge, made to show how a car mod fits together.
```

### The model

- One **`.glb`** file, in metres, at the car's real size.
- In the `.glb`, **+Y is up and the car's nose points to +Z**. In Blender that is the nose pointing to **-Y**, with the usual "+Y Up"
  export setting on.
- The middle of the wheelbase is at 0, and the ground is at height 0.
- **Leave the wheels out.** The game draws the donor's, placed by `wheelbase_mm` and the two `track_mm` values. For your own
  rims, make a [wheel mod](WHEEL_PACKS.md) and name it in `[model] wheel` (32 characters at most).
- Textures are **8-bit PNG, inside the `.glb`** (Blender: set **Images** to PNG). JPEG textures show up white.

**The names of the materials** tell the game what they are:

| Name contains | What it becomes |
|---|---|
| `paint` or `body` | takes the paint color |
| `glass` or `window` | glass (set the material's blend mode to Blend to see through it) |
| `chrome` or `metal` | shiny metal |
| `head`, `lamp` or `light` | a lamp |
| `tail` or `brake` | lights up when braking |
| anything else | its own color or texture |

### Lamps, paints and exhaust

- `[lamps]` places the glows, `x y z` in metres in the model: x to the side, y up, z forward. Keep each list to six or fewer: the game drops longer ones.
- In `[paints]`, start a color with `FE` instead of `FF` (`#FEC800`). `FF` there can give the paint chip the wrong color.
- Always set `exhaust`, one point for each pipe, or the flames come out where the donor has its pipes.
- If the driver's head comes through the roof, add `driver = no` under `[model]`.

### The pictures

| Line | Size | What it is |
|---|---|---|
| `picture` | 640 x 448 | the dealer's showroom picture |
| `thumb` | 128 x 84, see-through background | the small icon in lists |
| `logo` | 256 x 80, see-through background | the car's name as a logo |

Without `picture` and `thumb` the car shows the **donor's**, so add at least those two. Without `logo` the dealer page has only the
car's name at the bottom.

---

## Checking your mod

**In the game:** **R-Spec Menu > Mods** lists each mod. The log, `gt4r.log` in the game's data folder, says why a car or track was
left out. In 1.2.0-rc1 a track mod can say **"nothing this game reads"** there although it works: look for the track in Arcade.

**With `gt4tool`** (it comes with the desktop version of the game), before you start the game:

```bash
gt4tool modcar game.iso my_mod
```

prints each car's weight, power, gears and parts next to its donor's, with any mistake in the file.

```bash
gt4tool course-recipe game.iso my_mod/courses/my_track.ini test_track
```

builds a recipe track, or says what is wrong with it.

| Problem | Usual reason |
|---|---|
| The track is not in Arcade | it is at the **end** of its page. Check `category`, and that `cars` is 2 or more |
| "There is no course file" | the `.ini` has a `base` line and the mod has a file in `files/crs/` too. Keep one. Without a `base`, check that the file has the same name as the `.ini` |
| The track's name is cut off | add `short_name` |
| The track has another track's photo | add `photo` |
| The mod does not install | the `.zip` holds another `.zip`, or the mod's folder is buried several folders deep |
| The car is not in the game | `donor` or `label` is wrong: run `gt4tool modcar` |
| The car is at the wrong dealer | `maker` is not spelled the game's way |
| The car is white | its textures are JPEG, or are not inside the `.glb` |
| The car faces backwards | the nose must point to +Z in the `.glb` |
| The wheels are not in the arches | `wheelbase_mm` and the `track_mm` values do not match the model |
| It works for you but not for others | they have an older version of the game or of the mod |
