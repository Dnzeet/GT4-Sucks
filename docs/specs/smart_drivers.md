# The smarter drivers

Ours, not the game's: an option of Quick race, off by default. The driving is VeganPizza40's Pace AI from
[GT3 Race Edition](https://github.com/VeganPizza40/GT3-Race-Edition) (`src/sim/exact/pace_ai.*`, `race.cpp`; MIT), ported to
Gran Turismo 4's cars, tires and roads.

| File | What it holds |
|---|---|
| `src/gt4r/sim/ai/pace_ai.*` | the racing line, the speed plan, the driving, the racecraft. Knows no session |
| `src/gt4r/sim/ai/pace_practice.*` | the practice before the race, the levels, the option's value, the plans kept |
| `src/gt4r/sim/ai/drivers.cpp` | `Field::smart_path`, `smart_guess`, `smart_drive`: what the driver sees and where its outputs go |
| `RaceWorld::smart_field` | which races have them |

## How it drives

- **Line**: the course's main driving line moved to the least curving line the road and the walls leave room for, a point
  every 2 m. The search is ours: Race Edition's leaned towards the shortest line, which on wide streets turned in far too tight. The line's length counts
  too, more where the road turns tightly. Tarmac and kerbs count as road (materials 0, 1, 7 to 12), the pit lane does not.
- **Plan**: a speed for every point of the lap from the car's grip, downforce and brakes (the values the game's own driver
  reads), braking back from each corner.
- **Practice**: before the race each different car drives the course alone, and its plan is raised where it had grip left and
  lowered where it slid, ran wide or came in too fast. Each corner's best attempts are put together into one plan, which is
  driven again beside the quickest ones, and the best is kept. About
  20 minutes of driving a car at most, run without a picture on all the machine's threads but two, eight at most (`SmartSetup::threads`).
  Cars of one model, set up alike, share one practice, wherever they start and whatever their color. The plans are kept in the
  data folder's `smart_drivers`, each named by the course, the car and the build that found it: a car practices a course once a
  version of the game. The course's line is kept there too. A car that completes no lap is left to
  the game's driver.
- **Steering**: by the share of the front tires' grip the corner needs, read back through the tire's own slip curve. Race
  Edition's angle in proportion to it does not suit these tires, which have most of their grip at a small angle.
- **Level**: the share of that limit it races at: Easy 82 %, Normal 88.2, Hard 93, Professional 100. Easy and Normal also
  make a small mistake now and then, picked from the car, the lap and the place.
- **Traffic**: it leaves its line to pass on the side with room, keeps 2.5 m between centers side by side, holds its lane
  off the start until the first braking zone, and gives way to a car that laps it.

The game's own driver runs underneath the whole time. It has the start's hold, the rolling start, the pits, the recovery from
a spin and the end of the race; a car more than 12 m off the line goes back to it as well.
It judges a spin by the angle to its own line; while a smarter driver has the car, that angle is taken to the smart line
(`PaceCar::turned`), or a wide entry to a hairpin would count as one.

## Where it applies

Quick race's Arcade races, Gran Turismo mode events with opponents and custom races, for the computer's cars. Not on dirt or
snow, on a course without a lap or a drag strip, in license tests, missions, online races or Gran Turismo 4 Prologue.

## Replays

The race option `gt4r_smart_drivers` (100 x the rules' version + the level + 1) is one of the race's options, which replays
already store. Everything is in the console's arithmetic and in whole steps, and a practice's length is counted in simulated
time, so the same race always finds the same plans. A replay loaded later practices again before it plays. **A change to the
driving, the line or the practice must raise `SmartOption::kRules`**: a replay of another version then plays with the game's
drivers instead, and drifts from what was recorded.

A race with these drivers cannot be suspended: the snapshot has no place for their state.

## Checking

`gt4tool ai <disc> <course> [cars] [laps] smart=<0 to 3> [smart_cars=<n>] passes` races them headless (`smart_cars=2`: every
second car), beside the same command without `smart` for the game's drivers. `tests/test_smart_drivers.cpp` holds the tests.
