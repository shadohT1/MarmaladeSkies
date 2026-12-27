#version 120
// stock_greysky.frag
// MarmaladeSkies haze 171 187 206  (the clear horizon's colour: the world's fog fades into it, not the map's)
// MarmaladeSkies rate 25  (slow clouds: 25 redraws a second look smooth at Speed 1, fewer at lower speeds)
// MarmaladeSkies shapes 2  (layers of shapes() below, which the plugin draws into a map once per redraw)
// MarmaladeSkies light -0.750 0.433 0.500  158 152 142  56 64 79  (sun dir, sun RGB, ambient RGB for world lighting)
// Drawn at full resolution: at half, the fine cloud detail shimmered whenever the view moved.
// HD sky inspired by Tribes' greysky (A Dish Best Served Cold): a cold grey-blue day. Slate blue
// overhead, paling to a blue-white horizon; a thin high layer of soft heaps, and a broken
// low deck of rounded grey clouds that crowds the lower sky and thins out overhead, their tops lit
// cream by a hidden sun.
// Original work for MarmaladeSkies; only the stock sky's palette and layout are borrowed. Colours from
// in-game shots: about 0.30 0.35 0.48 overhead, 0.47 0.57 0.72 at 8 degrees, 0.69 0.75 0.81 at the horizon.
// Cloud engine from stock_marsdaycloud and stock_nitesky (puffs on a lattice that wraps with the wind,
// turned noise octaves, a two-stage march, lighting from cloud depth), here as two layers. Both are
// round, not drawn out along the wind: stretched layers looked smeared and flat in game.

uniform float iTime;
uniform float uAlpha;
uniform vec3 uHazeColor;
uniform float uHorizonBlend;
varying vec3 vRay;

const float PI = 3.14159265;
const float SUN_HEADING = 60.0;   // degrees; a camera at heading h faces (-sin h, cos h)
const float SUN_EL = 30.0;        // degrees up, hidden behind the high layer
const vec3 SUN_DIR = vec3(-0.75, 0.433013, 0.5);  // from the heading and elevation

const float PER = 128.0;     // value noise repeats every PER cells
const float WRAP_KM = 256.0; // the wind wraps here: a whole number of periods of every cloud pattern
const float PUFF_MEAN = 0.62;   // the puffs' average: far puffs smaller than a pixel fade to it
const vec2 ALONG = vec2(0.6, -0.8);  // the wind's direction

// The two layers: bottom and thickness in km above the camera, and cover. Their patterns are drawn
// 1.5 (low) and 2 (high) times larger than the engine's: at 1, the low heaps looked like popcorn.
const float LOW_BASE = 1.4;
const float LOW_THICK = 0.6;
const float LOW_COVER = 0.4;
const float HIGH_BASE = 5.0;
const float HIGH_THICK = 0.2;
const float HIGH_COVER = 0.45;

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
// layer. Layers smaller than about twice lod (km; the first layer's cells are cell0 km) fade out.
float billows(vec3 q, float lod, int count, float cell0) {
    float v = 0.0;
    float amp = 0.5;
    float cell = cell0;
    for (int k = 0; k < 5; k++) {
        if (k >= count) break;
        float w = smoothstep(1.5, 3.0, cell / lod);
        if (w <= 0.0) break;
        v += amp * w * (abs(noise128(q) * 2.0 - 1.0) - 0.5);
        q = vec3(2.0 * q.x - q.y, q.x + 2.0 * q.y, q.z * 2.23607) + vec3(17.0, 31.0, 5.3);
        amp *= 0.6;
        cell *= 0.44721;
    }
    return v;
}

// Puffs: one rounded bump per cell, its centre jittered. Its height is sqrt(max(puffs, 0)): 1 at a puff's
// centre, 0 at its rim and between puffs.
// The lattice repeats every `cells` along the wind, so it wraps with the wind.
float puffs(vec2 c, float cells) {
    // A puff's radius is 0.6 and its centre within 0.375 of its cell's, so only these 4 cells can reach c.
    vec2 i = floor(c - 0.5);
    float best = 9.0;
    for (int y = 0; y <= 1; y++) {
        for (int x = 0; x <= 1; x++) {
            vec2 n = i + vec2(float(x), float(y));
            vec2 m = mod(n, cells);
            vec2 j = vec2(hash3(vec3(m, 7.0)), hash3(vec3(m, 13.0))) - 0.5;
            vec2 q = n + 0.5 + j * 0.75 - c;
            best = min(best, dot(q, q));
        }
    }
    return 1.0 - best / 0.36;
}

// The most the lumps can add anywhere in the column over q (in cells of the broadest lumps, from z0 to z1): between two
// planes of a layer's lattice its noise only rises or falls, so its extremes lie on the planes or at the deck's faces.
// That is for the two broadest; the rest add at most 0.1764.
float mostLumps(vec2 q, float z0, float z1) {
    float a = 0.0, b = 0.5;
    for (float z = floor(z0); z < z1 + 1.0; z++) a = max(a, abs(noise128(vec3(q, clamp(z, z0, z1))) * 2.0 - 1.0));
    q = vec2(2.0 * q.x - q.y, q.x + 2.0 * q.y) + vec2(17.0, 31.0);
    z0 = z0 * 2.23607 + 5.3;
    z1 = z1 * 2.23607 + 5.3;
    for (float z = floor(z0); z < z1 + 1.0; z++) b = max(b, abs(noise128(vec3(q, clamp(z, z0, z1))) * 2.0 - 1.0));
    return (a - 0.5) * 0.5 + (b - 0.5) * 0.3 + 0.1764;
}

// A cloud layer's big shapes at p, km from the camera: heaps, lumps, cover and the most the fine detail adds. They are the
// same at every height, so the plugin draws them once per redraw into a map that shapeMap() reads.
#ifndef MARMALADE_SHAPES
#define shapeMap shapes
#endif
vec4 shapes(vec2 p, float layer) {
    bool low = layer < 0.5;
    float fs = low ? 0.666667 : 0.5;   // pattern km per km
    float u = dot(p * fs, ALONG) + mod(iTime * (low ? 0.008 : 0.012), WRAP_KM);  // pattern km along the wind
    float v = dot(p * fs, vec2(-ALONG.y, ALONG.x));                              // across it
    vec2 wp = vec2(noise128(vec3(u * 0.5, v * 0.5, 1.0)), noise128(vec3(u * 0.5, v * 0.5, 2.0))) - 0.5;
    // Round heaps (2.7 pattern km) carrying lumps (1 km): 96 and 256 per wrap.
    float big = puffs(vec2(u, v) * 0.375 + wp * 0.5, 96.0);
    float med = puffs(vec2(u, v) + wp * 0.9, 256.0);
    // Where the layer is thick, broken or open: broad patches (16 km) and smaller ones (4 km).
    float cov = noise3(vec3(u * 0.0625, v * 0.0625, low ? 3.0 : 13.0), 16.0) - 0.5
              + (noise3(vec3(u * 0.25, v * 0.25, low ? 7.0 : 17.0), 64.0) - 0.5) * 0.5;
    float base = low ? LOW_BASE : HIGH_BASE;
    return vec4(big, med, cov * 1.4 + (low ? LOW_COVER : HIGH_COVER),
                mostLumps(vec2(u, v) * 2.0, base * 2.0, (base + (low ? LOW_THICK : HIGH_THICK)) * 2.0));
}

// Signed cloud field at p (above 0 is cloud), in fractions of the layer's thickness. count 0 leaves out
// the fine detail (it adds at most about 0.6). Layer 0 is the low deck, 1 the high layer.
float field(vec3 p, float wind, float lod, int count, int layer) {
    bool low = layer == 0;
    float h = (p.z - (low ? LOW_BASE : HIGH_BASE)) / (low ? LOW_THICK : HIGH_THICK);
    float fs = low ? 0.666667 : 0.5;   // pattern km per km
    lod *= fs;
    float u = dot(p.xy * fs, ALONG) + wind;             // pattern km along the wind
    float v = dot(p.xy * fs, vec2(-ALONG.y, ALONG.x));  // across it
    vec4 sh = shapeMap(p.xy, float(layer));
    // Each puff fades to its average where it is too small.
    vec2 pf = mix(vec2(PUFF_MEAN), sqrt(max(sh.xy, 0.0)), smoothstep(1.5, 3.0, vec2(2.67, 1.0) / lod));
    // Where each layer sits, seen from the camera, as in the stock sky: the low deck crowds the lower
    // sky (full below about 11 degrees, gone by about 30); the high layer is thickest 12 to 35
    // degrees up and thin overhead. Sharper edges stood as a wall.
    float s = p.z / length(p);   // sine of the elevation
    float env = low ? smoothstep(0.5, 0.2, s)
                    : smoothstep(0.12, 0.3, s) * (1.0 - 0.7 * smoothstep(0.5, 0.85, s));
    float top = pf.x * 0.49 + pf.y * 0.35 + sh.z + (env - 1.0) * 1.8;
    // The detail stays within 0.577 of 0, and adds at most sh.w here. Skip it where it cannot matter: clear of
    // the cloud, where any value below 0 will do, and where the deck's lid decides.
    float lid = (0.97 - h) * 2.0;
    if (count > 0) {
        if (min(top + sh.w - h, h - 0.25 + sh.w * 0.3) < 0.0) return -1.0;
        if (min(top - 0.577 - h, (h - 0.424) * 2.0) > lid) return lid;
    }
    // Cauliflower lumps on the edges and undersides (2 per pattern km).
    float detail = billows(vec3(u * 2.0, v * 2.0, p.z * 2.0), lod, count, 0.5);
    top += detail;
    float base = 0.25 - detail * 0.3;
    return min(min(top - h, (h - base) * 2.0), lid);
}

float density(vec3 p, float wind, float lod, int count, float sharp, int layer) {
    float h = (p.z - (layer == 0 ? LOW_BASE : HIGH_BASE)) / (layer == 0 ? LOW_THICK : HIGH_THICK);
    if (h <= 0.076 || h >= 0.97) return 0.0;  // field() is below 0 there
    float f = field(p, wind, lod, count, layer);
    return clamp(min(f * sharp, min((h - 0.05) * 20.0, (0.97 - h) * 20.0)), 0.0, 1.0);
}

// How deep inside the cloud p is, for lighting.
float depthAt(vec3 p, float wind, float lod, int count, int layer) {
    float h = (p.z - (layer == 0 ? LOW_BASE : HIGH_BASE)) / (layer == 0 ? LOW_THICK : HIGH_THICK);
    if (h <= (count > 0 ? 0.076 : 0.25) || h >= 0.97) return 0.0;  // field() is below 0 there
    return max(field(p, wind, lod, count, layer) * 2.0, 0.0);
}

float hg(float mu, float g) {
    float g2 = g * g;
    return (1.0 - g2) / pow(1.0 + g2 - 2.0 * g * mu, 1.5);
}

// The clear sky by elevation (degrees): slate blue overhead to blue-white at the horizon.
vec3 skyAt(float e) {
    vec3 c = mix(vec3(0.68, 0.74, 0.81), vec3(0.47, 0.57, 0.72), smoothstep(0.5, 7.0, e));
    c = mix(c, vec3(0.36, 0.42, 0.57), smoothstep(7.0, 25.0, e));
    return mix(c, vec3(0.29, 0.34, 0.47), smoothstep(25.0, 50.0, e));
}

// March one layer along d (d.z > 0); returns the cloud's colour and its cover.
vec4 marchLayer(vec3 d, float pix, float mu, float el, float wind, int layer) {
    bool low = layer == 0;
    float base0 = low ? LOW_BASE : HIGH_BASE;
    float thick = low ? LOW_THICK : HIGH_THICK;
    float t0 = base0 / d.z;
    float t1 = min((base0 + thick) / d.z, t0 + 16.0);
    int coarse = low ? 40 : 24;
    int fine = low ? 48 : 28;
    // Both layers are as dense as cloud: a translucent high layer showed each heap's whole height,
    // smeared toward the horizon.
    float sigmaView = 14.0;
    float sigma = low ? 14.0 : 8.0;
    float dtC = max(0.03, (t1 - t0) / float(coarse));
    float tc = t0;
    float tHit = -1.0;
    for (int i = 0; i < 40; i++) {
        if (i >= coarse || tc > t1) break;
        if (field(d * tc, wind, max(dtC, tc * pix * 1.5), 0, layer) > -0.88) { tHit = max(tc - dtC, t0); break; }
        tc += dtC;
    }
    float T = 1.0;
    vec3 light = vec3(0.0);
    if (tHit >= 0.0) {
        vec3 L = SUN_DIR;
        // Capped: the sun is hidden behind haze, and the full glow toward it washed the clouds out white.
        float phase = min(mix(hg(mu, 0.6), hg(mu, -0.2), 0.3) * 0.45, 0.55);
        // Pale sun, cream on the low deck's tops (brighter washed the sunward clouds out white);
        // grey-blue skylight, brighter on the thin high layer.
        vec3 sunC = vec3(1.0, 0.92, 0.78) * (low ? 2.0 : 1.4);
        vec3 amb = low ? vec3(0.34, 0.39, 0.5) : vec3(0.5, 0.55, 0.65);
        tc = tHit;
        for (int i = 0; i < 48; i++) {
            if (i >= fine || tc > t1) break;
            float dt = clamp(tc * 0.004, 0.02, 0.08);
            float lod = max(dt, tc * pix * 1.5);
            float sharp = clamp(0.2 / (tc * pix * 1.5), 4.0, 25.0);
            vec3 p = d * tc;
            float den = density(p, wind, lod, 5, sharp, layer);
            if (den > 0.003) {
                float od = depthAt(p + L * 0.05, wind, lod, 5, layer) * 0.12
                         + depthAt(p + L * 0.2, wind, lod, 5, layer) * 0.2
                         + depthAt(p + L * 0.6, wind, max(lod, 0.08), 0, layer) * 0.3
                         + depthAt(p + L * 1.5, wind, max(lod, 0.08), 0, layer) * 0.4;
                float tau = od * sigma;
                float sunLight = exp(-tau) * phase + 0.12 * exp(-tau * 0.4) * mix(1.0, phase, 0.5)
                               + 0.03 * exp(-tau * 0.15);
                float h = (p.z - base0) / thick;
                vec3 lum = sunC * sunLight + amb * mix(0.6, 1.0, h);
                float ext = exp(-den * sigmaView * dt);
                light += T * (1.0 - ext) * lum;
                T *= ext;
                if (T < 0.02) break;
            }
            tc += dt;
        }
    }
    float cover = 1.0 - T;
    vec3 cloud = light / max(cover, 1e-3);
    float peak = max(cloud.r, max(cloud.g, cloud.b));
    cloud *= (peak > 0.9) ? (0.9 + (peak - 0.9) / (1.0 + (peak - 0.9) * 4.0)) / peak : 1.0;
    // Far cloud fades into the pale air near the horizon.
    cloud = mix(skyAt(min(el, 3.0)), cloud, exp(-t0 / (low ? 30.0 : 80.0)));
    return vec4(cloud, cover);
}

void main() {
    vec3 d = normalize(vRay);
    float pix = max(length(fwidth(d)), 1e-4);   // radians per pixel
    float el = degrees(asin(clamp(d.z, -1.0, 1.0)));
    float mu = dot(d, SUN_DIR);

    vec3 col = skyAt(el);
    if (d.z > 0.01) {
        // The high layer, behind the low deck (24 m/s; wraps after 21333.3 s).
        vec4 hi = marchLayer(d, pix, mu, el, mod(iTime * 0.012, WRAP_KM), 1);
        col = mix(col, hi.rgb, hi.a * smoothstep(3.0, 12.0, el));
        // The low deck (8 m/s; wraps after 32000 s), gone before its far edge (the march ends at 0.6
        // degrees, where it stood as a hard grey line).
        vec4 lo = marchLayer(d, pix, mu, el, mod(iTime * 0.008, WRAP_KM), 0);
        col = mix(col, lo.rgb, lo.a * smoothstep(1.5, 5.0, el));
    }

    // Horizon fog: the map's own haze in the last few degrees.
    // At the horizon itself the sky is the fog's colour, fading to its own over 12 degrees: the far ground
    // stands fully fogged right under the horizon, so any difference there showed as a hard line (over 6 the
    // side away from a sunset still read as a band).
    float fog = max(exp(-max(el, 0.0) * 0.6) * uHorizonBlend, (1.0 - smoothstep(0.0, 12.0, el)) * min(uHorizonBlend * 4.0, 1.0));
    col = mix(col, uHazeColor, clamp(fog, 0.0, 1.0));
    // A fixed screen dither so the smooth gradients do not band at 8 bits.
    // Keyed to the view direction, not gl_FragCoord: reading the screen position kept the sky out of the plugin's
    // cached view, so it was drawn in full every frame (about 10 ms).
    col += (hash3(floor(d * 2048.0)) - 0.5) / 255.0;
    gl_FragColor = vec4(col, uAlpha);
}
