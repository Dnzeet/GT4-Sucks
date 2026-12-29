#include "gt4r/app/settings_help.h"

#include <iterator>

namespace gt4r {

namespace {

struct Help {
    std::string_view label, text;
};
constexpr Help kHelp[] = {
    // Display
    {"Screen", "Play in a window or on the whole screen."},
    {"Aspect ratio", "The shape of the game's picture. Fill the screen follows the window's own shape."},
    {"Two-player split", "Where the two halves of a split screen are. Side by side needs a picture of 16:9 or wider."},
    {"Game menus", "Let the game's menus use the whole width of a wide screen, or keep them at 4:3."},
    {"Stretch images to 16:9", "For mods whose pictures are drawn narrow for a television that stretches them."},
    {"VSync", "Lowest input delay shows each picture at once; No tearing waits for the display."},
    {"Frame rate target", "The most pictures a second to draw. Unlimited follows the display."},
    {"Thermal control", "Lowers the frame rate as the device warms up, and raises it again as it cools."},
    {"Race display", "Speed, place, times and map as the disc draws them, in the style of Gran Turismo 7, or as a mod draws them."},
    {"Frame rate counter", "Shows the frames a second in a corner of the screen."},
    {"Gamma", "How bright the middle tones of the picture are."},
    {"Performance benchmark", "Measures this device, and sets what Automatic stands for in the settings below."},
    {"Anti-aliasing", "Smooths the edges of cars and scenery. More needs a faster GPU."},
    {"Anisotropic filtering", "Keeps the road's surface sharp in the distance."},
    {"Texture compression", "Uses less graphics memory for mods' large textures."},
    {"3D resolution", "The size races are drawn at, compared with the window."},
    {"Dynamic resolution", "Lowers the 3D resolution for a moment when the GPU cannot keep up."},
    {"Tire smoke quality", "The size tire smoke is drawn at. Reduced is faster."},
    {"Car reflection method", "How the reflections on the cars' paint are worked out."},
    {"Scenery draw order", "Grouped is faster on phones and tablets; the game's order is the console's."},
    {"Weather effects", "Rain, lightning and storm light on the mod courses that have them. From the next race."},
    {"Cars and prizes in menus", "The size cars and prizes are drawn at in the game's menus."},
    {"Menu car reflections", "The floor's reflection and the backdrop behind cars in the menus."},
    {"Car detail in races", "Which of its models a car uses in a race. Higher has more triangles."},
    {"Generate LODs for mod cars", "Makes simpler models for mod cars that have none, for when they are far away."},
    {"Draw distance in races", "Original leaves out far scenery as the console does; Unlimited draws all of it."},
    {"Showroom wheels in races", "Uses the detailed wheels of the car dealers in races too."},
    {"Lighting & shading", "HDR & bloom adds glow to bright light; Full adds modern lighting to the cars and the course."},
    {"Ray tracing", "True shadows and reflections. Needs Full lighting and a fast GPU."},
    {"Tire spray & dust", "Volumetric spray and dust behind the tires, or the game's own."},
    {"Loading pages", "Quick goes on as soon as everything is loaded; Original stays as long as the console's."},
    {"3D renderer", "What draws the 3D picture. Change it only when something is drawn wrong. After a restart."},
    {"Graphics driver", "What draws the picture now."},
    // Audio
    {"Output device", "Where the sound is played."},
    {"Music volume", "How loud the music is, over the game's own setting."},
    {"Effects volume", "How loud engines, tires and the menus are, over the game's own setting."},
    {"Sounds behind you", "How sounds behind the car are sent. A surround decoder can place them."},
    {"Sample interpolation", "How sounds are played at another pitch. PS2 sounds like the console, Sinc the clearest."},
    {"Sounds at once", "How many sounds can play together. More keeps every car's engine in a full grid."},
    {"Race songs", "The music in races: the game's, your own files, or both."},
    {"Next race starts with", "Whether the next race goes on in the list or plays the same song again."},
    {"Music folder", "Where your songs are looked for."},
    {"Open the music folder", "Opens the folder, to copy songs into it."},
    {"Allow music access", "Android has to let the game read your music files."},
    {"Songs", "How many songs were found. Choose it to look again."},
    {"Song on the race's pause", "Shows the song's title on the pause menu, and lets you skip it there."},
    // Controls
    {"Player 1's controls", "Which device player 1 drives with, and what every button does."},
    {"Player 2's controls", "Which device player 2 drives with, and what every button does."},
    {"Another window in front", "Whether controllers still work while another window is in front."},
    {"Xbox controllers", "How Xbox controllers are read. Change it if yours does not work."},
    {"Layout", "Move and size the on-screen controls."},
    {"On-screen controls", "When the controls on the touch screen are shown."},
    {"Steering", "How you steer on the touch screen."},
    {"Pedals", "How a pedal on the touch screen knows how hard it is pressed."},
    {"Steering drag for full lock", "How far a finger moves to turn the wheel all the way."},
    {"Tilt for full lock", "How far the device is tilted to turn the wheel all the way."},
    {"Look around", "Look to the sides by dragging on the open part of the screen."},
    {"Controls' opacity", "How clearly the on-screen controls are seen."},
    {"Controls' size", "How large the on-screen controls are."},
    {"Pedals on the", "Which side of the screen has the pedals."},
    {"Phone vibration", "Lets the phone or handheld itself vibrate when its own controls have no motor."},
    // Views & replays
    {"Views", "Which views the view button goes through in a race."},
    {"In-car camera", "Whether the view from inside the car shakes with the road."},
    {"New camera", "Makes a view of your own, on a car of your choice."},
    {"Import cameras", "Adds the cameras of a file."},
    {"Export all cameras", "Saves your cameras to a file, to share them or keep them."},
    {"Status", "Whether this camera is among a race's views."},
    {"Edit the view", "Place this camera on a car."},
    {"Order", "The camera's place among your views."},
    {"Duplicate", "Makes a copy of this camera."},
    {"GT4 photo pause", "What the pause of a replay opens: the game's own photo page, or ours with the video export."},
    {"Heat haze", "The shimmering air over a hot road in replays."},
    {"Vignette", "The darker corners of the picture in replays."},
    {"Motion blur", "Shutter blur follows the movement as a film camera does; Original trail is the console's."},
    {"Depth of field", "Blurs what the replay's camera is not focused on."},
    // Disc & saves
    {"Open a disc image", "Choose another disc image to play."},
    {"Save folder", "Where games, replays and photos are kept. A folder a sync app shares keeps several devices the same."},
    {"Open the save folder", "Opens the folder with your saved games."},
    {"Saved games", "Load, start, delete or move your games."},
    {"Internet server", "The server that races over the internet meet through."},
    {"Upload best laps", "Asks after a race whether your best lap goes to the online scoreboard."},
    {"See the times", "The fastest laps on every track."},
    {"Check for updates", "Whether a new version is looked for when the game starts."},
    {"Online version check", "Whether the version online play needs is looked up when the game starts."},
    {"Check now", "Looks for a new version."},
    {"Download update", "Opens the update that is ready."},
    {"Release notes", "What is new in the latest version."},
    {"Show what you're playing", "Your friends on Discord see what you are doing in the game."},
    {"Show the join code", "Friends on Discord can join your online race with its code."},
    {"Starts in", "What opens first: the game itself, or this menu."},
    {"Data folder", "Where the settings, the mods and the logs are."},
    {"Screenshots (F12)", "Opens the folder with your screenshots."},
    {"Log of this session", "What the game has written down since it started, for a problem report."},
    {"Log of the session before", "The log of the last time the game ran, for a crash report."},
    {"Copy both logs", "Puts both logs on the clipboard, to paste into a problem report."},
    // Mods
    {"Install a mod", "Choose a mod's .zip file. It can also be dropped on the window."},
    {"Mods folder", "Where the mods are. Each has a folder of its own."},
    {"Texture packs", "Whether the mods' larger pictures are used."},
    {"Save the game's textures", "Writes the disc's textures to files, to make a texture pack from."},
    {"Add a PCSX2 texture pack", "Uses a folder of replacement textures made for PCSX2."},
    {"In the game", "Whether this mod is used."},
    {"For the discs", "Which discs this mod is used with."},
    {"Move up", "A mod higher in the list wins where two change the same file."},
    {"Move down", "A mod higher in the list wins where two change the same file."},
    {"Its folder", "Opens this mod's folder."},
    {"Remove", "Deletes this mod's folder."},
    // Leaderboard
    {"Cars", "Which cars' times are shown."},
    {"See it on the web", "Opens the leaderboard's page in your browser."},
};

} // namespace

std::string_view settings_help(std::string_view label) {
    for (const Help& h : kHelp)
        if (h.label == label) return h.text;
    return {};
}

} // namespace gt4r
