#version 120
// stock_nitesky.frag
// MarmaladeSkies haze 37 6 2  (the horizon glow's average round the sky: the world's fog fades into it, not the map's)
// MarmaladeSkies rate 40  (slow clouds: 40 redraws a second look smooth at Speed 1, fewer at lower speeds)
// MarmaladeSkies shapes 2  (layers of shapes() below, which the plugin draws into a map once per redraw)
// MarmaladeSkies light -0.635 -0.763 0.122  189 76 51  38 14 10  (sun dir, sun RGB, ambient RGB for world lighting)
// Drawn at full resolution: at half, the fine cloud detail shimmered whenever the view moved.
// HD sky inspired by Tribes' nitesky (Temple of Doom): a huge yellow sun with a red top setting into
// a black horizon, long glowing streaks either side, and big heaps of cloud lit red from below all
// round the horizon except straight away from the sun.
// Original work for MarmaladeSkies; only the stock sky's palette and layout are borrowed. Layout
// measured in game on Temple of Doom: sun at heading ~140 (the map's azimuth 140.25), about 16 degrees
// across, the lower third hidden at about 5 degrees up; red cloud from 5 to 35 degrees up.
// Cloud engine from stock_marsdaycloud (puffs on a lattice that wraps with the wind, turned noise
// octaves, a two-stage march, lighting from cloud depth), lit from the sun on the horizon.

uniform float iTime;
uniform float uAlpha;
uniform vec3 uHazeColor;
uniform float uHorizonBlend;
varying vec3 vRay;

const float PI = 3.14159265;
const float SUN_HEADING = 140.25;  // degrees; a camera at heading h faces (-sin h, cos h)
const float SUN_EL = 7.0;         // degrees up, the disc's centre
const float SUN_R = 8.2;          // degrees, the disc's radius
const float NA = 48.0;            // pattern cells round the horizon (7.5 degrees each)

const float PER = 128.0;     // value noise repeats every PER cells
const float WRAP_KM = 256.0; // the wind wraps here: a whole number of periods of every cloud pattern
const float BASE_KM = 1.6;   // deck bottom and thickness, in km above the camera
const float THICK_KM = 0.7;
// Extinction per km at full density, seen directly and for light. Lower than the day decks' 35 so
// the edges thin out softly against the black instead of reading as cut-outs.
const float SIGMA_VIEW = 14.0;
const float SIGMA = 14.0;
const float PUFF_MEAN = 0.62;   // the puffs' average: far puffs smaller than a pixel fade to it
const vec2 ALONG = vec2(0.6, -0.8);  // the wind's direction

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

// Noise layers on the band round the horizon: q.x counts cells round it (period per0), q.y cells up.
// Each layer is twice as fine and repeats twice as often, so every layer closes round the horizon and
// the wind's wrap is a whole period. Layers finer than about two pixels (lod, in cells of the first
// layer) fade out. fold: 0 plain noise, 1 folded into rounded billows.
float band(vec3 q, float lod, int count, float fold, float per0) {
    float v = 0.0;
    float amp = 0.5;
    float m = 1.0;
    for (int k = 0; k < 6; k++) {
        if (k >= count) break;
        float w = smoothstep(1.5, 3.0, 1.0 / (m * lod));
        if (w <= 0.0) break;
        float n = noise3(vec3(q.x * m + float(k) * 13.0, q.y * m, q.z + float(k) * 7.0), per0 * m);
        v += amp * w * (mix(n, abs(n * 2.0 - 1.0), fold) - 0.5);
        m *= 2.0;
        amp *= 0.55;
    }
    return v;
}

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

// Where the stock sky has cloud, seen from the camera: a band 5 to 35 degrees up (by the deck base's
// elevation over this point), clear just above the sun, where the stock sky has only glowing streaks.
float envelope(vec2 p) {
    float eb = degrees(atan(BASE_KM, max(length(p), 1e-3)));
    float dhp = mod(atan(-p.x, p.y) - radians(SUN_HEADING) + PI, 2.0 * PI) - PI;
    return smoothstep(3.5, 8.0, eb) * (1.0 - smoothstep(24.0, 40.0, eb))
         * (1.0 - 0.85 * exp(-dhp * dhp / 0.1));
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
vec4 shapes(vec2 p, float layer) {
    float u = dot(p, ALONG) + mod(iTime * 0.003, WRAP_KM);  // km along the wind
    float v = dot(p, vec2(-ALONG.y, ALONG.x));              // km across it
    if (layer > 0.5) {
        vec2 q = vec2(u, v) * 2.0;
        return vec4(noise128(vec3(q, 3.0)), noise128(vec3(q, 4.0)), noise128(vec3(q, 5.0)), noise128(vec3(q, 6.0))) * 8.0 - 4.0;
    }
    vec2 wp = vec2(noise3(vec3(u * 0.5, v * 0.5, 1.0), 64.0), noise3(vec3(u * 0.5, v * 0.5, 2.0), 64.0)) - 0.5;
    // Heaps (2.7 km) carrying smaller lumps (1 km).
    float big = puffs(vec2(u * 0.375, v * 0.3) + wp * 0.5, 96.0);
    float med = puffs(vec2(u * 1.0, v * 0.8) + wp * 0.9, 256.0);
    // Where the deck is thick, broken or open: broad patches (16 km) and smaller ones (4 km).
    float cov = noise3(vec3(u * 0.0625, v * 0.0625, 3.0), 16.0) - 0.5
              + (noise3(vec3(u * 0.25, v * 0.25, 7.0), 64.0) - 0.5) * 0.5;
    return vec4(big, med, cov * 1.4 + 0.3 + (envelope(p) - 1.0) * 1.8,
                mostFiner(vec2(u, v) * 2.0, BASE_KM * 2.0, (BASE_KM + THICK_KM) * 2.0));
}

// Signed cloud field at p (above 0 is cloud), in fractions of the deck's thickness. count 0 leaves out
// the fine detail (it adds at most about 0.85).
float field(vec3 p, float wind, float lod, int count) {
    float h = (p.z - BASE_KM) / THICK_KM;
    vec4 sh = shapeMap(p.xy, 0.0);
    // Each puff fades to its average where it is too small.
    vec2 pf = mix(vec2(PUFF_MEAN), sqrt(max(sh.xy, 0.0)), smoothstep(1.5, 3.0, vec2(2.67, 1.0) / lod));
    float top = pf.x * 0.49 + pf.y * 0.35 + sh.z;
    float lid = (0.97 - h) * 2.0;
    // Cauliflower lumps on the edges and undersides (2 per km: four periods per wrap).
    float detail = 0.0;
    if (count > 0) {
        vec4 n = shapeMap(p.xy, 1.0);
        vec3 s = smoothstep(vec3(3.0, 4.0, 5.0), vec3(4.0, 5.0, 6.0), vec3(p.z * 2.0));
        detail = 0.5 * smoothstep(1.5, 3.0, 0.5 / lod) * (abs(mix(mix(mix(n.x, n.y, s.x), n.z, s.y), n.w, s.z)) * 0.25 - 0.5);
        // The finer ones stay within 0.327 of 0, and add at most sh.w here. Skip them where they cannot matter: clear of
        // the cloud, where any value below 0 will do, and where the deck's lid decides.
        if (min(top + (detail + sh.w) * 1.15 - h, h - 0.25 + (detail + sh.w) * 0.3) < 0.0) return -1.0;
        if (min(top + (detail - 0.327) * 1.15 - h, (h - 0.25 + (detail - 0.327) * 0.3) * 2.0) > lid) return lid;
        float u = dot(p.xy, ALONG) + wind;             // km along the wind
        float v = dot(p.xy, vec2(-ALONG.y, ALONG.x));  // km across it
        detail += finer(vec3(u * 2.0, v * 2.0, p.z * 2.0), lod, 0.5);
    }
    top += detail * 1.15;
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

void main() {
    vec3 d = normalize(vRay);
    float pix = max(length(fwidth(d)), 1e-4);   // radians per pixel
    float pixD = degrees(pix);
    float el = degrees(asin(clamp(d.z, -1.0, 1.0)));
    float hd = atan(-d.x, d.y);                  // heading, radians
    float dh = mod(hd - radians(SUN_HEADING) + PI, 2.0 * PI) - PI;  // heading from the sun, -PI..PI
    float hs = radians(SUN_HEADING);
    float se = radians(SUN_EL);
    vec3 sunDir = vec3(-sin(hs) * cos(se), cos(hs) * cos(se), sin(se));
    float ang = degrees(acos(clamp(dot(d, sunDir), -1.0, 1.0)));  // degrees from the sun's centre

    float cosEl = max(cos(radians(el)), 0.2);

    // How much light reaches each heading: strong toward the sun, a faint remnant round the sides,
    // none straight away from it.
    float toSun = exp(-dh * dh / 0.8);
    float round = 0.5 + 0.5 * cos(dh);
    // The cloud is lit nearly all round (in the stock sky it is as red 90 degrees off as beside the
    // sun), fading out only in the quarter facing away.
    float lit = smoothstep(-0.95, 0.0, cos(dh)) * (0.75 + 0.45 * toSun);

    // Black night sky, a deep red afterglow low down toward the sun.
    vec3 col = vec3(0.0);
    col += vec3(0.42, 0.07, 0.02) * toSun * exp(-max(el - 3.0, 0.0) / 7.0);
    col += vec3(0.10, 0.012, 0.006) * round * round * exp(-max(el - 3.0, 0.0) / 10.0);

    // The band round the horizon, in pattern cells; the wind drifts it slowly round
    // (one cell in 2500 s, the wrap after NA cells).
    float w = mod(iTime * 0.0004, NA);
    float x = hd / (2.0 * PI) * NA + w;
    // Cells one pixel covers: across (round the horizon) and up.
    float lodX = pix * NA / (2.0 * PI * cosEl);

    // The sun: bright yellow, with one red-orange band across the top, its lower edge slightly tilted.
    float disc = smoothstep(SUN_R + pixD, SUN_R - pixD, ang);
    float t = clamp((el - (SUN_EL - SUN_R)) / (2.0 * SUN_R), 0.0, 1.0);
    float tilt = -degrees(dh) * cosEl / SUN_R * 0.1;
    vec3 sunCol = mix(vec3(1.0, 0.9, 0.16), vec3(0.98, 0.3, 0.04), smoothstep(0.69, 0.73, t + tilt));
    sunCol *= 1.0 - 0.3 * pow(clamp(ang / SUN_R, 0.0, 1.0), 4.0);
    // Its own glow, wide along the horizon.
    float halo = exp(-ang / 5.0) * 0.7 + exp(-ang / 18.0) * 0.55;
    col += vec3(0.9, 0.2, 0.035) * halo * exp(-max(el - SUN_EL, 0.0) / 9.0);

    // Thin strata near the horizon, very long and flat (cells 15 by 0.7 degrees; 7.5 wide looked
    // wavy): glowing streaks either side of the sun, and faint bands across its red top.
    float lodS = max(lodX * 0.5, pixD / 0.7);
    // A gentle warp up and down so the streaks break and taper instead of running as even grooves.
    float elw = el + (noise3(vec3(x * 0.25, el / 4.0, 60.0), NA * 0.25) - 0.5) * 2.0;
    float st = band(vec3(x * 0.5, elw / 0.7 + 4.0, 50.0), lodS, 4, 0.0, NA * 0.5);
    float strata = (0.35 + 0.65 * smoothstep(-0.25, 0.25, st)) * smoothstep(3.0, 6.0, el) * (1.0 - smoothstep(16.0, 26.0, el));
    col += vec3(0.95, 0.27, 0.05) * strata * 0.6 * toSun * exp(-ang / 32.0) * (1.0 - disc);
    // Faint strata over the red top of the sun only; the yellow part is clean in the stock sky.
    sunCol = mix(sunCol, vec3(0.75, 0.12, 0.03), smoothstep(0.12, 0.3, st) * 0.4 * smoothstep(0.66, 0.76, t + tilt));
    col = mix(col, sunCol, disc);

    // Red cloud: a deck of heaps marched as a volume, lit level from the sun on the horizon, so the
    // sides facing it glow and the heaps behind fall into shadow. (Two flat noise versions looked
    // low quality next to the volumetric skies.)
    float t0 = BASE_KM / max(d.z, 1e-4);
    float t1 = min((BASE_KM + THICK_KM) / max(d.z, 1e-4), t0 + 16.0);
    float ebFar = degrees(atan(BASE_KM, length(d.xy) * t1));
    if (el > 3.5 && ebFar < 40.0) {
        float wc = mod(iTime * 0.003, WRAP_KM);   // 3 m/s; wraps after 85333.3 s
        // Level with the sun: tilted down, the light left the thin deck through its base at once
        // and every heap was lit evenly; level, heaps shade the ones behind them.
        vec3 L = vec3(-sin(hs), cos(hs), 0.0);
        const int COARSE = 40;
        float dtC = max(0.03, (t1 - t0) / float(COARSE));
        float tc = t0;
        float tHit = -1.0;
        for (int i = 0; i < COARSE; i++) {
            if (tc > t1) break;
            if (field(d * tc, wc, max(dtC, tc * pix * 1.5), 0) > -0.88) { tHit = max(tc - dtC, t0); break; }
            tc += dtC;
        }
        float T = 1.0;
        vec3 light = vec3(0.0);
        if (tHit >= 0.0) {
            float mu = dot(d, sunDir);
            float phase = mix(hg(mu, 0.6), hg(mu, -0.2), 0.3) * 0.45;
            vec3 sunC = mix(vec3(0.95, 0.1, 0.03), vec3(1.0, 0.36, 0.08), exp(-ang / 16.0)) * 2.0;
            vec3 amb = vec3(0.035, 0.004, 0.003);
            tc = tHit;
            for (int i = 0; i < 48; i++) {
                if (tc > t1) break;
                float dt = clamp(tc * 0.004, 0.02, 0.08);
                float lod = max(dt, tc * pix * 1.5);
                // Softer edges than the day decks: dusk cloud is wispy against the black.
                float sharp = clamp(0.2 / (tc * pix * 1.5), 4.0, 25.0);
                vec3 p = d * tc;
                float den = density(p, wc, lod, 5, sharp);
                if (den > 0.003) {
                    float od = depthAt(p + L * 0.05, wc, lod, 5) * 0.12
                             + depthAt(p + L * 0.2, wc, lod, 5) * 0.2
                             + depthAt(p + L * 0.6, wc, max(lod, 0.08), 0) * 0.3
                             + depthAt(p + L * 1.5, wc, max(lod, 0.08), 0) * 0.4;
                    float tau = od * SIGMA;
                    float sunLight = exp(-tau) * phase + 0.12 * exp(-tau * 0.4) * mix(1.0, phase, 0.5)
                                   + 0.03 * exp(-tau * 0.15);
                    vec3 lum = sunC * sunLight + amb;
                    float ext = exp(-den * SIGMA_VIEW * dt);
                    light += T * (1.0 - ext) * lum;
                    T *= ext;
                    if (T < 0.02) break;
                }
                tc += dt;
            }
        }
        float cover = 1.0 - T;
        vec3 cloud = light / max(cover, 1e-3) * lit;
        float peak = max(cloud.r, max(cloud.g, cloud.b));
        cloud *= (peak > 0.9) ? (0.9 + (peak - 0.9) / (1.0 + (peak - 0.9) * 4.0)) / peak : 1.0;
        // Far banks sink into the dusk.
        cover *= exp(-t0 / 40.0);
        col = mix(col, cloud, cover);
    }

    // Below the sun's foot (about 5 degrees up) sky, sun and cloud fade into a deep red afterglow on the
    // horizon, strong under the sun and dim round the sides, so the fog (this sky's haze tag, the glow's
    // average) is not black under the setting sun. Below the horizon it dims slowly: no hard line.
    vec3 glowH = (vec3(0.40, 0.07, 0.02) * toSun + vec3(0.09, 0.012, 0.006) * round * round + vec3(0.012, 0.002, 0.001))
               * smoothstep(-12.0, 0.0, el);
    col = mix(glowH, col, smoothstep(3.2, 5.4, el));

    // Horizon fog: the map's own haze in the last degree.
    // At the horizon itself the sky is the fog's colour, fading to its own over 12 degrees: the far ground
    // stands fully fogged right under the horizon, so any difference there showed as a hard line (over 6 the
    // side away from a sunset still read as a band).
    float fog = max(exp(-max(el, 0.0) * 1.5) * uHorizonBlend, (1.0 - smoothstep(0.0, 12.0, el)) * min(uHorizonBlend * 4.0, 1.0));
    col = mix(col, uHazeColor, clamp(fog, 0.0, 1.0));
    // A fixed screen dither so the dark red gradients do not band at 8 bits.
    // Keyed to the view direction, not gl_FragCoord: reading the screen position kept the sky out of the plugin's
    // cached view, so it was drawn in full every frame (about 10 ms).
    col += (hash3(floor(d * 2048.0)) - 0.5) / 255.0;
    gl_FragColor = vec4(col, uAlpha);
}
