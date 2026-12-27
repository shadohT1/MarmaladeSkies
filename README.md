# MarmaladeSkies

Skies that move to your music, for Starsiege: Tribes 1.40 (AfterHope 1.41 `Tribes.exe`, OpenGL).

Play music in Spotify, a browser or any other player and the sky reacts to it. Game sounds are left out when Windows allows it.

[![MarmaladeSkies showcase](https://img.youtube.com/vi/qJawWEWzt8I/maxresdefault.jpg)](https://youtu.be/qJawWEWzt8I)

## Install

Download the zip from [Releases](https://github.com/shadohT1/MarmaladeSkies/releases), then copy into your Tribes folder:

| From the zip | To |
|---|---|
| `MarmaladeSkies.dll` | `plugins\` |
| everything inside `shaders\` | `plugins\MarmaladeSkies\` |
| `SkyPicker.acs.cs` | `config\Modules\` |
| the `config\libs\` folder | `config\libs\` |

Start Tribes in OpenGL mode. More skies: [MarmaladeSkies-ShadertoyPack](https://github.com/shadohT1/MarmaladeSkies-ShadertoyPack).

## Choosing a sky

Press **Alt+K** in a game to open the sky picker. Up and down choose a line, left and right change it, and the sky changes behind the menu. Press Alt+K again to close it; your settings are saved.

The picker takes the arrow keys only while it is open. Under the binds in Options you can set your own keys for **Sky menu**, **Custom skies on/off**, **Next sky** and **Previous sky**. Once you use your own **Sky menu** key, Alt+K stops opening the picker. If the TangerineTrees terrain menu is open, opening the sky picker closes it, since both use the arrow keys. It needs a config that has `Core\Hud.cs`, such as LastHope. With any other config, use the console commands below.

With the zip's `config\libs\` folder copied to your Tribes `config\libs\`, the picker is a window with tabs that also works with the mouse: click a tab, the `<` `>` arrows or a `[x]` box, or drag a slider. The line under the settings explains the selected one. To set an exact value, type it in the units the line shows (75 for 75 percent) and press Enter; while the menu is open the number keys go to it. That folder holds the parts of [t1-script-libs](https://github.com/tr1bes/t1-script-libs) the window uses (MIT licence, in the folder), with two changes: its sliders cost nothing while the menu is closed, and they can still be dragged after you leave a game and load another map. A full t1-script-libs install from December 2026 or later works too (an older one gives the plain list), but until it includes [the slider fix](https://github.com/tr1bes/t1-script-libs/pull/2), its sliders cannot be dragged after you leave a game, until you restart Tribes. Without it, the picker is a plain list worked by the arrow keys. Its tabs are **Sky** (sky, custom skies on/off, follow the map, change every), **Music** (music reaction, speed) and **Screen** (horizon fog, resolution, sky lighting).

**Follow the map** (Sky tab) gives each map the HD version of its own stock sky, such as `stock_litesky` on maps with the Litesky sky and `stock_aliensky_cloudyday` on alien-world maps such as Emerald Valley. Maps whose sky has no HD version yet keep their own sky. You can still pick any sky by hand; the next map follows again.

**Sky lighting** (Screen tab) is how strongly the sky colors the light on players, vehicles, weapons, items and turrets. The HD versions of the stock skies have their own light; with the other skies the map's stays. It is never brighter than the map's own light, and at most 20% darker. With TangerineTrees 0.7.0 or later the terrain follows the sky's light too. `0` turns it off.

If the game slows down, lower **Resolution** in the picker. On a slow graphics card a 3D sky is a little blurry while you turn, and sharp again when you stop: that keeps the game fast.

## Console commands

The picker covers the first group. All commands start with `MarmaladeSkies::`, for example `MarmaladeSkies::Next();`.

| Command | What it does |
|---|---|
| `Enable();` `Disable();` `Toggle();` | Turn the sky on or off |
| `Next();` `Prev();` `Random();` | Change the sky |
| `FollowMap(1);` | Each map picks the HD version of its stock sky, or keeps its own (`0` = off) |
| `AutoCycle(seconds);` | Change the sky on a timer (`0` = off) |
| `SetGain(1);` `SetSpeed(1);` | How strongly it reacts to music, and how fast it moves |
| `SetHorizonBlend(0.35);` | Blend into the fog at the horizon (`0` to `1`) |
| `SetSkyQuality(100);` | Resolution of 3D skies, percent of the screen (`25` to `100`) |
| `SetLightStrength(1);` | How strongly the sky lights players, vehicles and items (`0` to `1`; `0` = the map's own light) |
| `Save();` | Save the settings to `plugins\MarmaladeSkies.ini` |
| | |
| `List();` `SetShader("storm");` | List the skies, or pick one by number or part of its name |
| `SetFade(2);` | Crossfade time in seconds |
| `SetSkyRate(60);` | Most sky updates per second (`0` = every frame); slow clouds use fewer. Looking around always runs at full FPS |
| `SetHaze(r, g, b);` `SetHaze(map);` `ResetHaze();` | Fog and horizon color: your own (`0` to `255`), the map's, or (default) each sky's own horizon color, followed smoothly as it changes. Skies without one use the map's |
| `SetAlpha(1);` `SetBlend(0);` | Opacity, and `1` for additive blending over the stock sky |
| `SetProjection(0);` | Flat skies only: `0` dome, `1` cube, `2` screen |
| `SetLight(sr, sg, sb, ar, ag, ab);` `SetLight(map);` `ResetLight();` | Light on players, vehicles and items: your own sun and ambient color (`0` to `255`), the map's, or (default) each sky's own |
| `HidePlanets(1);` | Hide the stock sun, planets and lens flare |
| `ExcludeGameAudio(1);` | Ignore the game's own sounds |
| `Load();` `ResetPrefs();` | Read the settings file again, or go back to defaults |
| `Reload();` | Load changed or added sky files |
| `Info();` | Show version, audio source and status |

## Make your own

Skies are GLSL `.frag` files, and most single-file Shadertoy shaders work as they are. See [SHADERS.md](SHADERS.md).

## Build

Run `build.cmd` with the Visual Studio C++ x86 tools installed. `build.cmd check` also runs the audio and OpenGL tests, and `build.cmd cost` lists what each 3D sky costs your graphics card.

## License

MIT, see [LICENSE](LICENSE).
