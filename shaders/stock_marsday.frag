#version 120
// stock_marsday.frag
// MarmaladeSkies haze 209 174 108  (the clear horizon's colour: the world's fog fades into it, not the map's)
// MarmaladeSkies rate 40  (slow clouds: 40 redraws a second look smooth at Speed 1, fewer at lower speeds)
// MarmaladeSkies shapes 2  (layers of shapes() below, which the plugin draws into a map once per redraw)
// MarmaladeSkies light -0.612 0.354 0.707  190 156 118  68 62 46  (sun dir, sun RGB, ambient RGB for world lighting)
// Drawn at full resolution: at half, the fine cloud detail shimmered whenever the view moved.
// HD sky inspired by Tribes' marsday (Criss Cross): a dusty Mars day. A salmon-pink sky overhead fades
// to sandy yellow haze at the horizon; between them a ring of low cloud, heavy and olive-khaki in the
// south-west, broken into cream-lit heaps elsewhere, leaves the sky open overhead.
// Original work for MarmaladeSkies; only the stock sky's palette and layout are borrowed. From in-game
// shots: sky 1.0 0.59 0.45 above 35 degrees, haze about 0.80 0.66 0.40 below 10; cloud 8 to 35 degrees
// up, shadowed about 0.42 0.40 0.29, lit 0.85 0.60 0.42; the heaviest cloud at headings 180 to 270.
// The map's sun: azimuth 60, incidence 45.
// Cloud engine from stock_marsdaycloud: puffs on a lattice that wraps with the wind, turned noise
// octaves, continuous density, detail faded by step and pixel size, lighting from cloud depth.

uniform float iTime;
uniform float uAlpha;
uniform vec3 uHazeColor;
uniform float uHorizonBlend;
varying vec3 vRay;

const float PER = 128.0;     // value noise repeats every PER cells
const float WRAP_KM = 256.0; // the wind wraps here: a whole number of periods of every pattern below
const float BASE_KM = 1.6;   // deck bottom and thickness, in km above the camera
const float THICK_KM = 0.7;
// Extinction per km at full density. Seen directly the cloud is dense, as low water cloud is: at 14 a ray
// grazing a heap's rim crossed too little cloud and the edges faded over a wide band (debug view of
// cover). Lighting keeps a lower value so the undersides stay lit; 60 showed the march's steps as bands.
const float SIGMA_VIEW = 35.0;
const float SIGMA = 14.0;
const float PUFF_MEAN = 0.62; // the puffs' average, measured: far puffs smaller than a pixel fade to it
// The wind runs along this horizontal direction; the heaps are a little longer across it.
const vec2 ALONG = vec2(0.6, -0.8);
// The maps' sun: azimuth 60, incidence 45. Read as a heading (a camera at heading h faces (-sin h, cos h))
// and 45 degrees up.
const vec3 SUN = vec3(-0.612, 0.354, 0.707);
// Heading 225, where the stock sky's cloud is heaviest.
const vec2 HEAVY = vec2(0.7071, -0.7071);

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
// layer. Layers smaller than about twice lod (km; the first layer's cells are cell0 km) fade out; the
// weights only fall, so stopping early is exact.
float layers(vec3 q, float lod, int count, float cell0) {
    float v = 0.0;
    float amp = 0.5;
    float cell = cell0;
    for (int k = 0; k < 5; k++) {
        if (k >= count) break;
        float w = smoothstep(1.5, 3.0, cell / lod);
        if (w <= 0.0) break;
        v += amp * w * (noise128(q) - 0.5);
        q = vec3(2.0 * q.x - q.y, q.x + 2.0 * q.y, q.z * 2.23607) + vec3(17.0, 31.0, 5.3);
        amp *= 0.6;
        cell *= 0.44721;
    }
    return v;
}

// Cauliflower detail: like layers(), but each layer is folded (|2n - 1|), so it makes rounded bulges with
// sharp creases between them, the way a heap's edge and underside are built of smaller heaps. Plain
// smooth noise left the heaps looking like inflated pillows. Range per layer -0.5..0.5, as layers(). The
// broadest layer, with cells of `cell` km, is missing here: field() reads it from the shape map.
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
// Continuous everywhere (nearest of the 3x3 cells around). The lattice repeats every `cells` along the
// wind: WRAP_KM times the cells per km, so it wraps with the wind.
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
    // A hemisphere: steep at its rim, so a heap's edge stays crisp even close overhead.
    return 1.0 - best / 0.36;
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
    float u = dot(p, ALONG) + mod(iTime * 0.006, WRAP_KM);  // km along the wind
    float v = dot(p, vec2(-ALONG.y, ALONG.x));              // km across it
    if (layer > 0.5) {
        vec2 q = vec2(u, v) * 2.0;
        return vec4(noise128(vec3(q, 3.0)), noise128(vec3(q, 4.0)), noise128(vec3(q, 5.0)), noise128(vec3(q, 6.0))) * 8.0 - 4.0;
    }
    // A warp so the heaps bend and merge instead of sitting on a mesh (0.5 per km: 128 cells per wrap).
    vec2 wp = vec2(noise3(vec3(u * 0.5, v * 0.5, 1.0), 64.0), noise3(vec3(u * 0.5, v * 0.5, 2.0), 64.0)) - 0.5;
    // Heaps (2.7 km) carrying smaller lumps (1 km).
    float big = puffs(vec2(u * 0.375, v * 0.3) + wp * 0.5, 96.0);
    float med = puffs(vec2(u * 1.0, v * 0.8) + wp * 0.9, 256.0);
    // Where the deck is thick, broken or open: broad patches (16 km) and smaller ones (4 km).
    float cov = noise3(vec3(u * 0.0625, v * 0.0625, 3.0), 16.0) - 0.5
              + (noise3(vec3(u * 0.25, v * 0.25, 7.0), 64.0) - 0.5) * 0.5;
    // Seen from the camera: heavier toward the south-west, and no cloud overhead or at the far horizon
    // (by the elevation of the deck's base above this column). Both change only over tens of degrees.
    float r = max(length(p), 1e-3);
    float eb = degrees(atan(BASE_KM, r));
    float sw = dot(p / r, HEAVY);
    cov += 0.3 * sw + 0.12;
    cov -= (1.0 - smoothstep(1.5, 5.0, eb) * (1.0 - smoothstep(30.0, 46.0, eb))) * 1.2;
    return vec4(big, med, cov * 1.4 + 0.12, mostFiner(vec2(u, v) * 2.0, BASE_KM * 2.0, (BASE_KM + THICK_KM) * 2.0));
}

// Signed cloud field at p (above 0 is cloud), in fractions of the deck's thickness. count 0 leaves out
// the fine detail (it adds at most about 0.85).
float field(vec3 p, float wind, float lod, int count) {
    float h = (p.z - BASE_KM) / THICK_KM;
    vec4 sh = shapeMap(p.xy, 0.0);
    // Each puff fades to its average where it is too small for the pixel: far off the deck closes into banks.
    vec2 pf = mix(vec2(PUFF_MEAN), sqrt(max(sh.xy, 0.0)), smoothstep(1.5, 3.0, vec2(2.67, 1.0) / lod));
    // How high this column's cloud reaches: a dome over each heap, so tops are rounded and bases flat.
    float top = pf.x * 0.49 + pf.y * 0.35 + sh.z;
    float lid = (0.97 - h) * 2.0;
    // Cauliflower lumps on the edges and undersides (2 per km: 512 per wrap, four periods). Strong enough
    // to shape the outline, so the heaps break up instead of reading as smooth domes.
    float detail = 0.0;
    if (count > 0) {
        vec4 n = shapeMap(p.xy, 1.0);
        vec3 s = smoothstep(vec3(3.0, 4.0, 5.0), vec3(4.0, 5.0, 6.0), vec3(p.z * 2.0));
        detail = 0.5 * smoothstep(1.5, 3.0, 0.5 / lod) * (abs(mix(mix(mix(n.x, n.y, s.x), n.z, s.y), n.w, s.z)) * 0.25 - 0.5);
        // The finer ones stay within 0.327 of 0, and add at most sh.w here. Skip them where they cannot matter: clear of
        // the cloud, where any value below 0 will do, and where the deck's lid decides.
        if (min(top + (detail + sh.w) * 0.85 - h, h - 0.25 + (detail + sh.w) * 0.3) < 0.0) return -1.0;
        if (min(top + (detail - 0.327) * 0.85 - h, (h - 0.25 + (detail - 0.327) * 0.3) * 2.0) > lid) return lid;
        float u = dot(p.xy, ALONG) + wind;             // km along the wind
        float v = dot(p.xy, vec2(-ALONG.y, ALONG.x));  // km across it
        detail += finer(vec3(u * 2.0, v * 2.0, p.z * 2.0), lod, 0.5);
    }
    top += detail * 0.85;
    // The base is lumpy too (a flat base seen from below is a featureless plane): between 0.08 and 0.42
    // of the thickness, never at 0, so the field stays below 0 at the deck's bottom.
    float base = 0.25 - detail * 0.3;
    return min(min(top - h, (h - base) * 2.0), lid);
}

// Cloud density, 0 to 1. sharp scales the heaps' edges: a few pixels wide whatever the distance (the deck
// is low, so a fixed softness is a wide blur overhead). The base and top of the deck keep a fixed
// softness of about 20 m, so the march's steps cannot slice them into bands.
float density(vec3 p, float wind, float lod, int count, float sharp) {
    float h = (p.z - BASE_KM) / THICK_KM;
    if (h <= 0.076 || h >= 0.97) return 0.0;  // field() is below 0 there
    float f = field(p, wind, lod, count);
    return clamp(min(f * sharp, min((h - 0.05) * 20.0, (0.97 - h) * 20.0)), 0.0, 1.0);
}

// How deep inside the cloud p is, for lighting (keeps growing where the density is already full).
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
    // The view angle one pixel covers here: at a wide FOV the screen's corners cover up to 4x less than its
    // centre, so they can show finer detail. Taken before any branch, where derivatives are valid.
    float pix = max(length(fwidth(d)), 1e-4);
    vec3 sun = normalize(SUN);
    float mu = dot(d, sun);
    float ep = max(d.z, 0.0);

    // Salmon-pink Mars sky overhead, through dusty peach to sandy yellow haze in the last 10 degrees, a
    // pale glow round the sun.
    float el = degrees(asin(clamp(d.z, -1.0, 1.0)));
    vec3 zenith = vec3(1.0, 0.59, 0.45);
    vec3 mid = vec3(0.90, 0.62, 0.44);
    vec3 horizon = vec3(0.82, 0.68, 0.42);
    vec3 sky = mix(horizon, mid, smoothstep(2.0, 14.0, el));
    sky = mix(sky, zenith, smoothstep(14.0, 34.0, el));
    float glow = 0.35 * pow(max(mu, 0.0), 16.0) + 0.1 * pow(max(mu, 0.0), 3.0);
    sky = mix(sky, vec3(1.0, 0.86, 0.72), clamp(glow, 0.0, 1.0));
    vec3 col = sky;

    float t0 = BASE_KM / max(d.z, 1e-4);
    if (d.z > 0.012 && t0 < 80.0) {
        float w = mod(iTime * 0.006, WRAP_KM);  // 6 m/s; wraps after 42666.7 s
        float t1 = min((BASE_KM + THICK_KM) / d.z, t0 + 16.0);

        // 1. Find where the cloud starts with long steps, heaps and patches only. The margin covers the
        //    most the fine detail can add, so no cloud is skipped.
        const int COARSE = 40;
        float dtC = max(0.03, (t1 - t0) / float(COARSE));
        float t = t0;
        float tHit = -1.0;
        for (int i = 0; i < COARSE; i++) {
            if (t > t1) break;
            if (field(d * t, w, max(dtC, t * pix * 1.5), 0) > -0.88) { tHit = max(t - dtC, t0); break; }
            t += dtC;
        }

        float T = 1.0;
        vec3 light = vec3(0.0);
        if (tHit >= 0.0) {
            // 2. March in with short steps that depend on distance only (or seams appear); detail is kept
            //    only where it is larger than the step and the pixel. No per-pixel jitter.
            float phase = mix(hg(mu, 0.5), hg(mu, -0.2), 0.3) * 0.45;
            vec3 sunCol = vec3(1.00, 0.82, 0.62) * 0.55; // high sun, peach through the dust
            vec3 ambTop = vec3(0.50, 0.50, 0.42);        // sage-grey tops
            vec3 ambBase = vec3(0.22, 0.24, 0.16);       // olive undersides
            t = tHit;
            for (int i = 0; i < 48; i++) {
                if (t > t1) break;
                float dt = clamp(t * 0.004, 0.02, 0.08);
                float lod = max(dt, t * pix * 1.5);
                // Edge sharpness from the pixel's size alone (a heap's slope is about 1.5 per km).
                float sharp = clamp(0.33 / (t * pix * 1.5), 10.0, 60.0);
                vec3 p = d * t;
                float den = density(p, w, lod, 5, sharp);
                if (den > 0.003) {
                    // Sun: one close sample with detail (lumps shade each other), then heaps only, reaching
                    // the top of the deck: thick middles shade, thin edges glow.
                    // The detailed sample carries most of the weight: it gives the undersides their lumps.
                    // A very short sample first, so each small lump shades its own far side.
                    float od = depthAt(p + sun * 0.03, w, lod, 5) * 0.12
                             + depthAt(p + sun * 0.1, w, lod, 5) * 0.2
                             + depthAt(p + sun * 0.3, w, max(lod, 0.08), 0) * 0.15
                             + depthAt(p + sun * 0.6, w, max(lod, 0.08), 0) * 0.2;
                    float tau = od * SIGMA;
                    float sunLight = exp(-tau) * phase + 0.35 * exp(-tau * 0.4) * mix(1.0, phase, 0.5)
                                   + 0.12 * exp(-tau * 0.15);
                    float h = (p.z - BASE_KM) / THICK_KM;
                    // Skylight from above through the cloud overhead: thin parts glow, thick ones dim.
                    float up = depthAt(p + vec3(0.0, 0.0, 0.05), w, lod, 5) * 0.15;
                    vec3 skyLight = vec3(0.20, 0.19, 0.15) * exp(-up * SIGMA * 0.5);
                    vec3 amb = mix(ambBase, ambTop * 0.6, smoothstep(0.0, 1.0, h)) + skyLight;
                    vec3 lum = sunCol * sunLight + amb;
                    float ext = exp(-den * SIGMA_VIEW * dt);
                    light += T * (1.0 - ext) * lum;
                    T *= ext;
                    if (T < 0.02) break;
                }
                t += dt;
            }
        }
        float cover = 1.0 - T;
        vec3 cloud = light / max(cover, 1e-3);
        // Roll off bright parts by their brightest channel, so sunlit tops stay cream instead of white.
        float peak = max(cloud.r, max(cloud.g, cloud.b));
        cloud *= (peak > 0.88) ? (0.88 + (peak - 0.88) / (1.0 + (peak - 0.88) * 4.0)) / peak : 1.0;
        // Dust between the camera and the cloud: distant banks fade toward a dull khaki, not the pink sky.
        cloud = mix(mix(sky, vec3(0.58, 0.56, 0.40), 0.6), cloud, 0.9 * exp(-t0 / 30.0));
        col = mix(col, cloud, cover);
    }

    // Horizon fog: the map's own haze in the last few degrees.
    // At the horizon itself the sky is the fog's colour, fading to its own over 12 degrees (d.z 0.208): the far
    // ground stands fully fogged right under the horizon, so any difference there showed as a hard line (over
    // 6 the side away from a sunset still read as a band).
    float fog = max(exp(-ep * 10.0) * uHorizonBlend, (1.0 - smoothstep(0.0, 0.208, d.z)) * min(uHorizonBlend * 4.0, 1.0));
    col = mix(col, uHazeColor, clamp(fog, 0.0, 1.0));
    gl_FragColor = vec4(col, uAlpha);
}
