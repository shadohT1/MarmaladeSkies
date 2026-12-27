# Writing skies for MarmaladeSkies

Put a `.frag` file in `plugins\MarmaladeSkies\` and run `MarmaladeSkies::Reload();`. Errors appear in the console.

Standard GLSL (`void main()`) and Shadertoy (`void mainImage(out vec4 fragColor, in vec2 fragCoord)`) both work. A Shadertoy shader that does not read `vRay` is wrapped onto the sky dome.

## Inputs

| Name | Meaning |
|---|---|
| `vRay` | Direction this pixel looks in, world space, `+Z` up |
| `iTime` `iTimeDelta` `iFrame` `iResolution` `iMouse` `iDate` `iSampleRate` | As on Shadertoy; the mouse stays idle |
| `iChannel0` | Audio, 512×2: spectrum at `y=0.25`, waveform at `y=0.75` |
| `uBass` `uMid` `uTreble` `uEnergy` `uBeat` | Audio levels, `0` to `1` |
| `uBassTime` `uMidTime` `uTrebleTime` `uBeatTime` | Clocks that run faster with the music and never go back |
| `uHazeColor` `uHorizonBlend` `uAlpha` | Horizon fog color and amount, sky opacity |
| `uProjection` | How flat skies are shown (`int`): `0` dome, `1` cube, `2` screen |
| `vUv` `vNdc` | Screen or buffer coordinates |
| `uPrevFrame` | The previous frame. Using it turns on 1024×1024 feedback |

## Getting a good result

- Use only `vRay` for position. Such a sky is drawn once per update at screen resolution and turned with the camera in between. A shader that also reads `vUv`, `gl_FragCoord`, `iResolution` or `uCamForward` is drawn every game frame.
- Make speed follow the music with the audio clocks. `iTime * uBass` makes the picture jump.
- A pattern chosen with `floor(time)` changes in one frame. Fade it to nothing before each change.
- The clocks grow for hours. Wrap what goes into a hash, or use integer hashes.
- For a soft, expensive sky, put `// MarmaladeSkies quality 60` in the file to draw it at 60% resolution.
- For clouds that only drift, put `// MarmaladeSkies rate 40` in the file: 40 updates a second at Speed 1 and fewer at lower Speeds (at least 4, or 10 while the view moves). Turning and stopping still update as needed. The slower the clouds, the lower the number can be: the stock skies use 10 to 40. Leave it out if the sky reacts to music or has fast motion.
- Noise is the main cost of a cloud sky. In a shader that mentions `MARMALADE_NOISE`, the plugin defines that name when `uniform sampler3D uNoise` is available: a 128×128×128 repeating texture of the stock skies' `hash3` at whole numbers, unfiltered. The texel at `(c + 0.5) / 128.0` holds the points `c`, `c` + x, `c` + y and `c` + x + y. Keep a fallback for when the name is not defined. Copy `noise128` from `stock_aliengreysky.frag`: it does both.
- To give the game's fog the sky's color, put `// MarmaladeSkies haze 172 164 247` in the file: the sky's own color (0 to 255) just above the horizon. Without it the fog keeps the map's color.
- If that color changes, add `live`: `// MarmaladeSkies haze 44 39 69 live`. The fog then follows the color just above the horizon, smoothly and about 0.7 seconds behind. The numbers are where it starts. A 3D sky that also reads `gl_FragCoord`, `iResolution` or `uCamForward` keeps the numbers, and multipass folders keep the map's color.
- A 3D sky meets the fog without a line if it ends with `col = mix(col, uHazeColor, (1.0 - smoothstep(0.0, 0.208, d.z)) * min(uHorizonBlend * 4.0, 1.0));`, where `d` is `normalize(vRay)`. Flat skies get this by themselves.

## Lighting the world

To let a sky light players, vehicles, weapons and items, put its light in a comment in the `.frag` file:

```glsl
// MarmaladeSkies light 0.501 0.622 0.602  184 179 170  54 67 71
```

The first three numbers point toward the sun (or moon), in the same space as `vRay`. Then come the sun color and the ambient color, `0` to `255`. A sky without this line, or a multipass folder, leaves the map's light as it is.

On models only the colors change: the sun stays where the map has it, and the brightness stays between 80% and 100% of the map's own.

## Multipass Shadertoy folders

Make a folder in `plugins\MarmaladeSkies\` with a unique name. Save each Shadertoy tab there as text: `Image.txt`, at least one of `Buffer A.txt` to `Buffer D.txt`, and `Common.txt` if used. Add `channels.txt`, copying the input thumbnails of each tab:

```text
size 864 488
#     iChannel0 through iChannel3, left to right
A     - D B A
B     A B - K
C     B - - -
D     - C B -
Image A B C D
```

`A` to `D` are buffers, `M` is the audio texture, `K` an idle keyboard and `-` is unused. Leave out rows for buffers the shader does not have. Buffers run in order, then Image; a pass that reads itself or a later buffer gets the previous frame.

Optional lines:

| Line | Effect |
|---|---|
| `refresh 30` | Update at most 30 times per second (1 to 240) |
| `world 16` | Fix the picture's center 16 degrees above the horizon, where you look when it starts |
| `loop 240` | Play 240 pre-rendered frames instead of running the passes; needs `refresh` |

Each side of `size` can be 1 to 2048. This needs GLSL 4.20 and RGBA32F framebuffers. Images, cubemaps, video, mipmaps and sampler options are not supported.

### World skies

`world` needs a `Sky.glsl` in the folder that replaces the shader's own camera. It must contain the line `#include "Common.txt"` once. Use a 2:1 size and build rays with `msSkyRay(uv)`, which returns a unit direction (forward `-Z`, up `+Y`).

For detail finer than the stored picture, add `Display.glsl` with `vec3 msDisplay(vec3 ray, sampler2D skyImage)`. It runs for every screen pixel each game frame. `iResolution.xy` is the screen size and `iChannelResolution[0].xy` the picture size.

### Pre-rendering a loop

With `refresh` and `loop` set, run `build.cmd multipass "path\to\MySky" bake` from this repository. It writes `Image.rgba` into the folder and blends the end into the start. Run it again after any change. The file takes 4 bytes per pixel per frame (864×488 at 240 frames is about 386 MiB) and must stay under 2 GiB. A missing file or one of the wrong size makes the loader skip the sky.

## Testing

`build.cmd multipass "path\to\MySky"` runs a folder through the OpenGL tests without starting the game.
