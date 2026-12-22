#version 120
// stock_lushdayclear.frag
// MarmaladeSkies haze 202 215 224  (the clear horizon's colour: the world's fog fades into it, not the map's)
// MarmaladeSkies rate 40  (slow clouds: 40 redraws a second look smooth at Speed 1, fewer at lower speeds)
// MarmaladeSkies light -0.612 0.354 0.707  182 180 176  58 66 80  (sun dir, sun RGB, ambient RGB for world lighting)
// HD sky inspired by Tribes' lushdayclear (Fleet Command, Lotus LT, Misty Links LT, SuperCross 2): a hazy
// summer day. Pale periwinkle blue overhead, milky toward the horizon, with thin veils of high cloud
// made of soft rounded puffs and stray wisps between them, thin enough to see the sky through,
// brightest toward the sun.
// Original work for MarmaladeSkies; only the stock sky's palette and layout are borrowed. (A first
// version with puffy fair-weather cumulus under a deep blue sky was too unlike the stock and looked
// cartoonish.)

uniform float iTime;
uniform float uAlpha;
uniform vec3 uHazeColor;
uniform float uHorizonBlend;
varying vec3 vRay;

const float PER = 128.0;      // value noise repeats every PER cells; the wind wraps after PER cells
const float CIRRUS_KM = 8.0;  // the veil's height
const float CELL_KM = 25.0;   // pattern cell: the broad veils are about this size
// The wind blows along this horizontal direction.
const vec2 ALONG = vec2(0.8, 0.6);
// The sun of SuperCross 2 (azimuth 60, incidence 45), read as a heading (a camera at heading h faces
// (-sin h, cos h)) and 45 degrees up.
const vec3 SUN = vec3(-0.612, 0.354, 0.707);

float hash3(vec3 c) {
    vec3 p = fract(c * vec3(0.1031, 0.1030, 0.0973));
    p += dot(p, p.yxz + 33.33);
    return fract((p.x + p.y) * p.z);
}

float noise3(vec3 x, float per) {
    vec3 i = floor(x);
    vec3 f = fract(x);
    f = f * f * (3.0 - 2.0 * f);
    vec2 o = vec2(1.0, 0.0);
    float a = hash3(mod(i, per)),          b = hash3(mod(i + o.xyy, per));
    float c = hash3(mod(i + o.yxy, per)),  d = hash3(mod(i + o.xxy, per));
    float e = hash3(mod(i + o.yyx, per)),  g = hash3(mod(i + o.xyx, per));
    float h = hash3(mod(i + o.yxx, per)),  k = hash3(mod(i + o.xxx, per));
    return mix(mix(mix(a, b, f.x), mix(c, d, f.x), f.y), mix(mix(e, g, f.x), mix(h, k, f.x), f.y), f.z);
}

// noise3(x, 128.0). Each texel of the plugin's texture holds hash3 of 4 neighbouring points, so 2 lookups replace 8 hashes.
#ifdef MARMALADE_NOISE
uniform sampler3D uNoise;
float noise128(vec3 x) {
    vec3 i = floor(x) + 0.5;
    vec3 f = fract(x);
    f = f * f * (3.0 - 2.0 * f);
    vec4 n = mix(texture3D(uNoise, i / 128.0), texture3D(uNoise, (i + vec3(0.0, 0.0, 1.0)) / 128.0), f.z);
    n.xy = mix(n.xz, n.yw, f.x);
    return mix(n.x, n.y, f.y);
}
#else
float noise128(vec3 x) { return noise3(x, 128.0); }
#endif

// Layered noise. Each finer layer is turned by the whole-number matrix [2 -1; 1 2] (27 degrees, sqrt 5
// finer), so no two layers share a grid, and whole numbers keep the wind's wrap a whole period in every
// layer. Layers smaller than about twice lod (cells one pixel covers; the first layer's cells are cell0)
// fade out.
float layers(vec3 q, float lod, int count, float cell0) {
    float v = 0.0;
    float amp = 0.5;
    float cell = cell0;
    for (int k = 0; k < 6; k++) {
        if (k >= count) break;
        float w = smoothstep(1.5, 3.0, cell / lod);
        if (w <= 0.0) break;
        v += amp * w * (noise128(q) - 0.5);
        q = vec3(2.0 * q.x - q.y, q.x + 2.0 * q.y, q.z * 2.23607) + vec3(17.0, 31.0, 5.3);
        amp *= 0.55;
        cell *= 0.44721;
    }
    return v;
}

// Rounded lumps: like layers(), but each layer is folded (|2n - 1|), which makes rounded bulges with
// creases between them. Range per layer -0.5..0.5, as layers().
float billows(vec3 q, float lod, int count, float cell0) {
    float v = 0.0;
    float amp = 0.5;
    float cell = cell0;
    for (int k = 0; k < 6; k++) {
        if (k >= count) break;
        float w = smoothstep(1.5, 3.0, cell / lod);
        if (w <= 0.0) break;
        v += amp * w * (abs(noise128(q) * 2.0 - 1.0) - 0.5);
        q = vec3(2.0 * q.x - q.y, q.x + 2.0 * q.y, q.z * 2.23607) + vec3(17.0, 31.0, 5.3);
        amp *= 0.55;
        cell *= 0.44721;
    }
    return v;
}

void main() {
    vec3 d = normalize(vRay);
    float pix = max(length(fwidth(d)), 1e-4);
    vec3 sun = normalize(SUN);
    float mu = dot(d, sun);
    float ep = max(d.z, 0.0);

    // Hazy summer sky: pale periwinkle overhead, milky toward the horizon, a soft white glow round the sun.
    vec3 zenith = vec3(0.50, 0.62, 0.88);
    vec3 horizon = vec3(0.80, 0.85, 0.88);
    vec3 sky = mix(horizon, zenith, pow(ep, 0.9));  // the haze reaches well up, as in the stock sky
    float glow = 0.4 * pow(max(mu, 0.0), 20.0) + 0.15 * pow(max(mu, 0.0), 4.0);
    sky = mix(sky, vec3(0.97, 0.97, 0.96), clamp(glow, 0.0, 1.0));
    vec3 col = sky;

    if (d.z > 0.01) {
        float w = mod(iTime * 0.0006, PER);   // 15 m/s in cells of 25 km; wraps after 213333 s
        // The veil lies on a shallow dome rather than a flat plane (DOME added to the height of the view):
        // near the horizon a flat layer squashed every puff into a streak, where the stock sky's wisps
        // stay round. Overhead the pattern is about as large as on a layer at CIRRUS_KM.
        const float DOME = 0.3;
        float s = CIRRUS_KM / CELL_KM;
        vec2 pc = d.xy * s / (d.z + DOME);
        vec2 a = vec2(dot(pc, ALONG), dot(pc, vec2(-ALONG.y, ALONG.x)));  // cells along, across the wind
        a.x += w;
        // Cells one pixel covers here (the dome's steepest direction).
        float lod = pix * s / ((d.z + DOME) * (d.z + DOME));
        // Warp: bends the broad veils into soft curving patches. Only the veils: warping the puffs as
        // well sheared them into parallel streaks (debug view of each layer).
        vec2 wp = vec2(layers(vec3(a, 3.0), lod, 3, 1.0), layers(vec3(a, 8.0), lod, 3, 1.0));
        vec2 q = a + wp * 0.5;  // (1.1 curled the wisps into swirls; 0.7 still drew them out)
        // Where the veils are: broad patches, barely longer along the wind than across.
        float shape = layers(vec3(q.x, q.y * 1.15, 1.0), lod, 3, 1.0);
        // Rounded puffs (about 8 km, with smaller ones on them) that make up the veils, as in the stock
        // sky, on the unwarped grid so they stay round. The game's 120 degree view already pulls fine
        // detail into streaks toward the screen edges, so the clouds rest on these, not on fine flecks.
        vec2 pq = a + wp * 0.1;
        float puff = billows(vec3(pq * 3.0, 13.0), lod, 4, 1.0 / 3.0);
        // Fine cottony texture (about 1 km), kept faint.
        float floc = layers(vec3(pq * 24.0, 29.0), lod, 3, 1.0 / 24.0);
        // The veils, with clear sky between them (folded noise averages below zero, hence the low
        // thresholds), and in them each puff with a soft but definite edge.
        // (Debug view: with the veil over -0.14..0.14 it was fully on over most of the sky and the puffs
        // filled whole patches solid white; now the veils leave gaps and density keeps rising into
        // the puffs' cores instead of topping out at their edges.)
        float veil = smoothstep(-0.11, 0.18, shape + puff * 0.5);  // (-0.06 left some views empty)
        // Each puff: a crisp edge (a short ramp, frayed by the flecks) up to about half density, then
        // rising gently into the core. (One long ramp from edge to core made every wisp a soft smudge;
        // a ramp of 0.1 cut them out like paper.)
        float m = puff + floc * 0.45;
        float dens = veil * smoothstep(-0.14, 0.06, m) * (0.45 + 0.55 * smoothstep(0.0, 0.35, m));
        // Faint stray wisps (about 12 km) scattered across the clear sky between the veils, as in the
        // stock sky, which has no wide empty stretches. Their own grid (scale 2: whole, so the wrap holds).
        float stray = billows(vec3(pq * 2.0 + vec2(41.0, 17.0), 47.0), lod, 4, 0.5);
        float sm = stray + floc * 0.4;
        dens = max(dens, smoothstep(-0.12, 0.08, sm) * (0.4 + 0.35 * smoothstep(0.02, 0.25, sm)));
        // Thin far off: fades into the haze toward the horizon.
        dens *= smoothstep(0.01, 0.15, d.z);
        // Ice veils: white, brighter toward the sun (forward scattering), never opaque.
        vec3 cirCol = mix(vec3(0.93, 0.95, 0.98), vec3(1.0, 1.0, 0.98), pow(max(mu, 0.0), 4.0));
        col = mix(col, cirCol, clamp(dens, 0.0, 1.0) * 0.64);  // (0.72 was brighter than stock's wisps)
    }

    // Horizon fog: the map's own haze in the last few degrees.
    // At the horizon itself the sky is the fog's colour, fading to its own over 12 degrees (d.z 0.208): the far
    // ground stands fully fogged right under the horizon, so any difference there showed as a hard line (over
    // 6 the side away from a sunset still read as a band).
    float fog = max(exp(-ep * 10.0) * uHorizonBlend, (1.0 - smoothstep(0.0, 0.208, d.z)) * min(uHorizonBlend * 4.0, 1.0));
    col = mix(col, uHazeColor, clamp(fog, 0.0, 1.0));
    gl_FragColor = vec4(col, uAlpha);
}
