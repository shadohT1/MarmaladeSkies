#version 120
// stock_lushsky_night.frag
// MarmaladeSkies haze 62 17 2 (the horizon glow's average round the sky: the world's fog fades into it, not the map's)
// MarmaladeSkies rate 40  (slow clouds: 40 redraws a second look smooth at Speed 1, fewer at lower speeds)
// MarmaladeSkies shapes 2  (layers of shapes() below, which the plugin draws into a map once per redraw)
// MarmaladeSkies light 0.707 0.000 0.707  168 96 36  42 22 14  (sun dir, sun RGB, ambient RGB for world lighting)
// Drawn at full resolution: at half, the fine cloud detail shimmered whenever the view moved.
// HD sky inspired by Tribes' lushsky_night (Reliquary): the last of a sunset under broken cloud. Black
// night above; heaps from low down to about 45 degrees up, lit gold on the side toward the sun in the
// west and dark brown away from it, orange-red low down, against a gold-to-red afterglow low in the
// west.
// Original work for MarmaladeSkies; only the stock sky's palette and layout are borrowed. From in-game
// shots: cloud 4 to 45 degrees up, brightest low at heading 270 (gold 0.78 0.56 0.20, orange 0.56
// 0.24 0.02), a lesser gold patch low at heading 0; black above 40 degrees and in the last 4.
// Cloud engine and shape from stock_alienight (puffs on a lattice that wraps with the wind, turned
// noise octaves, a two-stage march, lighting from cloud depth). Lit from beneath by a sun below the
// horizon, the heaps read in game as flat, then cartoonish, then painted (every lump a lit rim over a
// dark pocket); lit through from above the deck, like the accepted night skies, they shade softly from
// lit side to dark base.

uniform float iTime;
uniform float uAlpha;
uniform vec3 uHazeColor;
uniform float uHorizonBlend;
varying vec3 vRay;

// The light: from the west (heading 270; a camera at heading h faces (-sin h, cos h)), 45 degrees up,
// over the deck. 15 and 30 degrees lit only the sunward edges and left the rest dark.
const vec3 SUN_DIR = vec3(0.707107, 0.0, 0.707107);
const vec2 SUN_H = vec2(1.0, 0.0);

const float PER = 128.0;     // value noise repeats every PER cells
const float WRAP_KM = 256.0; // the wind wraps here: a whole number of periods of every cloud pattern
const float PUFF_MEAN = 0.62;   // the puffs' average: far puffs smaller than a pixel fade to it
const vec2 ALONG = vec2(0.6, -0.8);  // the wind's direction

// The deck: bottom and thickness in km above the camera, and cover. Its pattern is drawn 1.5 times
// larger than the engine's (at 1, heaps looked like popcorn).
const float BASE_KM = 1.8;
const float THICK_KM = 0.9;
const float COVER = 0.4;   // broken: black sky between the heaps, as in the stock sky
const float SIGMA_VIEW = 14.0;
const float SIGMA = 14.0;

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

// The lumps' noise in layers, but for the broadest, which field() reads from the shape map. Each is turned by the
// whole-number matrix [2 -1; 1 2] (27 degrees, sqrt 5 finer), so no two layers share a grid, and whole numbers keep the
// wind's wrap a whole period in every layer. Layers smaller than about twice lod (km) fade out; the broadest's cells are
// `cell` km.
float finer(vec3 q, float lod, float cell) {
    float v = 0.0;
    float amp = 0.5;
    for (int k = 0; k < 4; k++) {
        q = vec3(2.0 * q.x - q.y, q.x + 2.0 * q.y, q.z * 2.23607) + vec3(17.0, 31.0, 5.3);
        amp *= 0.6;
        cell *= 0.44721;
        float w = smoothstep(1.5, 3.0, cell / lod);
        if (w <= 0.0) break;
        v += amp * w * (abs(noise128(q) * 2.0 - 1.0) - 0.5);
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

// Where the stock sky has cloud, seen from the camera: a band from about 4 to 45 degrees up (by the
// deck base's elevation over this point), fading softly at both ends; a sharp top stood as a wall.
float envelope(vec2 p) {
    float eb = degrees(atan(BASE_KM, max(length(p), 1e-3)));
    return smoothstep(2.0, 6.0, eb) * (1.0 - smoothstep(28.0, 45.0, eb));
}

// The most the finer lumps can add anywhere in the column over q (in cells of the broadest lumps, from z0 to z1): between
// two planes of a layer's lattice its noise only rises or falls, so its extremes lie on the planes or at the deck's faces.
// That is for the first of them; the rest add at most 0.1764.
float mostFiner(vec2 q, float z0, float z1) {
    float b = 0.5;
    q = vec2(2.0 * q.x - q.y, q.x + 2.0 * q.y) + vec2(17.0, 31.0);
    z0 = z0 * 2.23607 + 5.3;
    z1 = z1 * 2.23607 + 5.3;
    for (float z = floor(z0); z < z1 + 1.0; z++) b = max(b, abs(noise128(vec3(q, clamp(z, z0, z1))) * 2.0 - 1.0));
    return (b - 0.5) * 0.3 + 0.1764;
}

// The deck's big shapes at p, km from the camera: heaps, lumps, cover and the most the finer lumps add. Layer 1 holds the
// broadest lumps' noise at the four heights where it bends; between those it blends smoothly. None of it depends on the
// height, so the plugin draws it once per redraw into a map that shapeMap() reads.
#ifndef MARMALADE_SHAPES
#define shapeMap shapes
#endif
const float FS = 0.666667;   // pattern km per km
vec4 shapes(vec2 p, float layer) {
    float u = dot(p * FS, ALONG) + mod(iTime * 0.008, WRAP_KM);  // pattern km along the wind
    float v = dot(p * FS, vec2(-ALONG.y, ALONG.x));              // across it
    if (layer > 0.5) {
        vec2 q = vec2(u, v) * 2.0;
        return vec4(noise128(vec3(q, 3.0)), noise128(vec3(q, 4.0)), noise128(vec3(q, 5.0)), noise128(vec3(q, 6.0))) * 8.0 - 4.0;
    }
    vec2 wp = vec2(noise128(vec3(u * 0.5, v * 0.5, 1.0)), noise128(vec3(u * 0.5, v * 0.5, 2.0))) - 0.5;
    // Round heaps (2.7 pattern km) carrying lumps (1 km): 96 and 256 per wrap.
    float big = puffs(vec2(u, v) * 0.375 + wp * 0.5, 96.0);
    float med = puffs(vec2(u, v) + wp * 0.9, 256.0);
    // Where the deck is thick, broken or open: broad patches (16 km) and smaller ones (4 km).
    float cov = noise3(vec3(u * 0.0625, v * 0.0625, 3.0), 16.0) - 0.5
              + (noise3(vec3(u * 0.25, v * 0.25, 7.0), 64.0) - 0.5) * 0.5;
    // Closing the far, low part of the band made a flat lid with black slits in game; it sinks into the
    // dark instead (marchDeck).
    return vec4(big, med, cov * 1.6 + COVER + (envelope(p) - 1.0) * 1.8,
                mostFiner(vec2(u, v) * 2.0, BASE_KM * 2.0, (BASE_KM + THICK_KM) * 2.0));
}

// Signed cloud field at p (above 0 is cloud), in fractions of the deck's thickness. count 0 leaves out
// the fine detail (it adds at most about 0.6).
float field(vec3 p, float wind, float lod, int count) {
    float h = (p.z - BASE_KM) / THICK_KM;
    lod *= FS;
    vec4 sh = shapeMap(p.xy, 0.0);
    // Each puff fades to its average where it is too small.
    vec2 pf = mix(vec2(PUFF_MEAN), sqrt(max(sh.xy, 0.0)), smoothstep(1.5, 3.0, vec2(2.67, 1.0) / lod));
    float top = pf.x * 0.49 + pf.y * 0.35 + sh.z;
    float lid = (0.97 - h) * 2.0;
    // Cauliflower lumps on the edges and undersides (2 per pattern km).
    float detail = 0.0;
    if (count > 0) {
        vec4 n = shapeMap(p.xy, 1.0);
        vec3 s = smoothstep(vec3(3.0, 4.0, 5.0), vec3(4.0, 5.0, 6.0), vec3(p.z * 2.0));
        detail = 0.5 * smoothstep(1.5, 3.0, 0.5 / lod) * (abs(mix(mix(mix(n.x, n.y, s.x), n.z, s.y), n.w, s.z)) * 0.25 - 0.5);
        // The finer ones stay within 0.327 of 0, and add at most sh.w here. Skip them where they cannot matter: clear of
        // the cloud, where any value below 0 will do, and where the deck's lid decides.
        if (min(top + detail + sh.w - h, h - 0.25 + (detail + sh.w) * 0.3) < 0.0) return -1.0;
        if (min(top + detail - 0.327 - h, (h - 0.25 + (detail - 0.327) * 0.3) * 2.0) > lid) return lid;
        float u = dot(p.xy * FS, ALONG) + wind;             // pattern km along the wind
        float v = dot(p.xy * FS, vec2(-ALONG.y, ALONG.x));  // across it
        detail += finer(vec3(u * 2.0, v * 2.0, p.z * 2.0), lod, 0.5);
    }
    top += detail;
    float base = 0.25 - detail * 0.3;
    return min(min(top - h, (h - base) * 2.0), lid);
}

float density(vec3 p, float wind, float lod, int count, float sharp) {
    float h = (p.z - BASE_KM) / THICK_KM;
    if (h <= 0.076 || h >= 0.97) return 0.0;  // field() is below 0 there
    float f = field(p, wind, lod, count);
    return clamp(min(f * sharp, min((h - 0.05) * 20.0, (0.97 - h) * 20.0)), 0.0, 1.0);
}

// How deep inside the cloud p is, for lighting.
float depthAt(vec3 p, float wind, float lod, int count) {
    float h = (p.z - BASE_KM) / THICK_KM;
    if (h <= (count > 0 ? 0.076 : 0.25) || h >= 0.97) return 0.0;  // field() is below 0 there
    return max(field(p, wind, lod, count) * 2.0, 0.0);
}

float hg(float mu, float g) {
    float g2 = g * g;
    return (1.0 - g2) / pow(1.0 + g2 - 2.0 * g * mu, 1.5);
}

// March the deck along d (d.z > 0); returns the cloud's colour and its cover.
vec4 marchDeck(vec3 d, float pix, float mu, float wind) {
    float t0 = BASE_KM / d.z;
    float t1 = min((BASE_KM + THICK_KM) / d.z, t0 + 16.0);
    float dtC = max(0.03, (t1 - t0) / 40.0);
    float tc = t0;
    float tHit = -1.0;
    for (int i = 0; i < 40; i++) {
        if (tc > t1) break;
        if (field(d * tc, wind, max(dtC, tc * pix * 1.5), 0) > -0.88) { tHit = max(tc - dtC, t0); break; }
        tc += dtC;
    }
    float T = 1.0, seen = 1.0;
    vec3 light = vec3(0.0);
    if (tHit >= 0.0) {
        vec3 L = SUN_DIR;
        // Capped: the full glow toward the light washes clouds out.
        float phase = min(mix(hg(mu, 0.6), hg(mu, -0.2), 0.3) * 0.45, 0.55);
        // Gold sunlight through the deck, uneven: broad brighter patches and duller ones (6 and 3 km).
        // Only the light changes, not the shape.
        vec3 ph = d * tHit;
        float pu = dot(ph.xy * 0.666667, ALONG) + wind;
        float pv = dot(ph.xy * 0.666667, vec2(-ALONG.y, ALONG.x));
        float gap = noise3(vec3(pu * 0.25, pv * 0.25, 21.0), 64.0)
                  + (noise128(vec3(pu * 0.5, pv * 0.5, 23.0)) - 0.5) * 0.6;
        float sunGap = mix(0.3, 1.2, smoothstep(0.3, 0.75, gap));
        // Strongest on the western sky, half as strong on the eastern.
        float az = 0.5 + 0.5 * dot(normalize(ph.xy + vec2(1e-4, 0.0)), SUN_H);
        vec3 sunC = vec3(1.0, 0.64, 0.26) * 5.5 * sunGap * mix(0.5, 1.0, az * az);
        // Dark brown where the sunlight does not reach.
        vec3 amb = vec3(0.10, 0.055, 0.035);
        float ebHit = degrees(atan(BASE_KM, max(length(ph.xy), 1e-3)));
        // Far heaps get little sunlight: thin and flat-bottomed, lit right through they read as flat
        // pancakes in game (stock_mudcloudnight). Here they stand dark against the afterglow.
        sunC *= mix(0.15, 1.0, smoothstep(8.0, 22.0, ebHit));
        // Orange-red on the low undersides from the afterglow along the horizon, strongest in the west.
        vec3 glowC = vec3(0.9, 0.3, 0.06) * (1.0 - smoothstep(12.0, 26.0, ebHit)) * mix(0.35, 1.0, az)
                   * (0.5 + 0.5 * sunGap);
        tc = tHit;
        for (int i = 0; i < 48; i++) {
            if (tc > t1) break;
            float dt = clamp(tc * 0.004, 0.02, 0.08);
            float lod = max(dt, tc * pix * 1.5);
            float sharp = clamp(0.2 / (tc * pix * 1.5), 4.0, 25.0);
            vec3 p = d * tc;
            float den = density(p, wind, lod, 5, sharp);
            if (den > 0.003) {
                float od = depthAt(p + L * 0.05, wind, lod, 5) * 0.12
                         + depthAt(p + L * 0.2, wind, lod, 5) * 0.2
                         + depthAt(p + L * 0.6, wind, max(lod, 0.08), 0) * 0.3
                         + depthAt(p + L * 1.5, wind, max(lod, 0.08), 0) * 0.4;
                float tau = od * SIGMA;
                float sunLight = exp(-tau) * phase + 0.12 * exp(-tau * 0.4) * mix(1.0, phase, 0.5)
                               + 0.03 * exp(-tau * 0.15);
                float h = (p.z - BASE_KM) / THICK_KM;
                // The glow fades into the cloud like the sunlight does, so it shades the heaps.
                vec3 lum = sunC * sunLight + amb * mix(1.0, 0.5, h)
                         + glowC * (1.0 - h) * (1.0 - h) * mix(0.35, 1.0, exp(-tau * 0.3));
                float ext = exp(-den * SIGMA_VIEW * dt);
                T *= ext;
                // Solid once 5% still shows through: the last 15% fades out faster, so stopping there never shows.
                float left = min(T, max(0.01, 1.4 * T - 0.06));
                light += (seen - left) * lum;
                seen = left;
                if (T < 0.05) break;
            }
            tc += dt;
        }
    }
    float cover = 1.0 - seen;
    vec3 cloud = light / max(cover, 1e-3);
    float peak = max(cloud.r, max(cloud.g, cloud.b));
    cloud *= (peak > 0.7) ? (0.7 + (peak - 0.7) / (1.0 + (peak - 0.7) * 4.0)) / peak : 1.0;
    // The farthest banks thin slowly, so they stay dark lumps against the afterglow behind them.
    cover *= exp(-max(t0 - 5.0, 0.0) / 14.0);
    return vec4(cloud, cover);
}

void main() {
    vec3 d = normalize(vRay);
    float pix = max(length(fwidth(d)), 1e-4);   // radians per pixel
    float el = degrees(asin(clamp(d.z, -1.0, 1.0)));

    // Black night, and behind the low cloud the sunset's afterglow down to the horizon: a gold-to-red core
    // in the west and a dim red round the rest, for the far banks to stand dark against. The fog (this
    // sky's haze tag) is the glow's average at the horizon. It sank to black there while the fog was the
    // map's grey (a band of glow down to the ground stood as a hard line), which left the fog black under
    // a sunlit sky. It varies only over tens of degrees, so it has no detail to streak.
    float west = 0.5 + 0.5 * dot(normalize(d.xy + vec2(1e-4, 0.0)), SUN_H);
    float core = pow(west, 6.0) * (1.0 - smoothstep(12.0, 32.0, el));
    vec3 col = mix(vec3(0.55, 0.16, 0.02), vec3(0.85, 0.48, 0.12), smoothstep(6.0, 20.0, el)) * core
             + vec3(0.12, 0.03, 0.005) * (1.0 - smoothstep(10.0, 26.0, el));
    if (d.z > 0.01) {
        // 8 m/s; wraps after 32000 s. The farthest banks thin into the glow over the last degrees.
        vec4 c = marchDeck(d, pix, dot(d, SUN_DIR), mod(iTime * 0.008, WRAP_KM));
        col = mix(col, c.rgb, c.a * smoothstep(1.0, 7.0, el));
    }
    // Below the horizon the glow dims slowly, so the line is soft where no ground covers it.
    col *= smoothstep(-12.0, 0.0, el);

    // Horizon fog: the map's own haze in the last few degrees.
    // At the horizon itself the sky is the fog's colour, fading to its own over 12 degrees: the far ground
    // stands fully fogged right under the horizon, so any difference there showed as a hard line (over 6 the
    // side away from a sunset still read as a band).
    float fog = max(exp(-max(el, 0.0) * 0.6) * uHorizonBlend, (1.0 - smoothstep(0.0, 12.0, el)) * min(uHorizonBlend * 4.0, 1.0));
    col = mix(col, uHazeColor, clamp(fog, 0.0, 1.0));
    // A fixed screen dither so the dark gradients do not band at 8 bits.
    // Keyed to the view direction, not gl_FragCoord: reading the screen position kept the sky out of the plugin's
    // cached view, so it was drawn in full every frame (about 10 ms).
    col += (hash3(floor(d * 2048.0)) - 0.5) / 255.0;
    gl_FragColor = vec4(col, uAlpha);
}
