#version 120
// stock_mudsky_day.frag
// MarmaladeSkies haze 214 188 143  (the clear horizon's colour: the world's fog fades into it, not the map's)
// MarmaladeSkies rate 40  (slow clouds: 40 redraws a second look smooth at Speed 1, fewer at lower speeds)
// MarmaladeSkies shapes 1  (layers of shapes() below, which the plugin draws into a map once per redraw)
// MarmaladeSkies light -0.501 0.622 0.602  186 167 126  68 62 45  (sun dir, sun RGB, ambient RGB for world lighting)
// Drawn at full resolution: at half, the fine cloud detail shimmered whenever the view moved.
// HD sky inspired by Tribes' mudsky_day (mudWorld, 6 maps): a hazy khaki-yellow alien sky, paler and warmer
// toward the horizon. A thin, broken deck of altocumulus: small puffs of about one size, set in soft rows
// across the wind and packing together toward the horizon, tinted by the dust they are seen through. Above
// it, faint fibrous streaks of high cirrus that brighten toward the sun.
// Original work for MarmaladeSkies; only the stock sky's palette and layout are borrowed.
// Cloud engine from stock_aliensky_cloudyday: turned octaves that still loop, continuous density, detail
// faded by step and pixel size, lighting from cloud depth.

uniform float iTime;
uniform float uAlpha;
uniform vec3 uHazeColor;
uniform float uHorizonBlend;
varying vec3 vRay;

const float PER = 128.0;     // value noise repeats every PER cells
const float WRAP_KM = 256.0; // the wind wraps here: a whole number of periods of every pattern below
const float BASE_KM = 3.5;   // deck bottom and thickness, in km above the camera
const float THICK_KM = 0.4;  // altocumulus is a thin layer, so light passes through and cores don't go black
const float SIGMA = 14.0;    // extinction per km at full density
const float CIRRUS_KM = 9.0; // the high fibrous layer
const float PUFF_MEAN = 0.49;   // the puffs' average, measured: far puffs smaller than a pixel fade to it
// The wind and the cirrus streaks run along this horizontal direction.
const vec2 ALONG = vec2(0.8, 0.6);
const vec3 SUN = vec3(-0.50, 0.62, 0.60); // afternoon sun, about 37 degrees up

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

// Puffs: one rounded bump per cell, its centre jittered so the rows stay loose. Its height is max(puffs, 0): 1 at a
// puff's centre, 0 at its rim and between puffs. Continuous everywhere (nearest of the 3x3 cells around). The lattice
// repeats every `cells` along the wind: WRAP_KM times the cells per km, so it wraps with the wind.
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

// The most the fine lumps can add anywhere in the column over q (in cells of the broadest lumps, from z0 to z1): between
// two planes of a layer's lattice its noise only rises or falls, so its extremes lie on the planes or at the deck's faces.
// That is for the two broadest; the rest add at most 0.1764.
float mostLumps(vec2 q, float z0, float z1) {
    float a = 0.0, b = 0.5;
    for (float z = floor(z0); z < z1 + 1.0; z++) a = max(a, noise128(vec3(q, clamp(z, z0, z1))));
    q = vec2(2.0 * q.x - q.y, q.x + 2.0 * q.y) + vec2(17.0, 31.0);
    z0 = z0 * 2.23607 + 5.3;
    z1 = z1 * 2.23607 + 5.3;
    for (float z = floor(z0); z < z1 + 1.0; z++) b = max(b, noise128(vec3(q, clamp(z, z0, z1))));
    return (a - 0.5) * 0.5 + (b - 0.5) * 0.3 + 0.1764;
}

// The deck's big shapes at p, km from the camera: small and large puffs, cover and the most the fine lumps add. They are
// the same at every height, so the plugin draws them once per redraw into a map that shapeMap() reads.
#ifndef MARMALADE_SHAPES
#define shapeMap shapes
#endif
vec4 shapes(vec2 p, float layer) {
    float u = dot(p, ALONG) + mod(iTime * 0.008, WRAP_KM);  // km along the wind
    float v = dot(p, vec2(-ALONG.y, ALONG.x));              // km across it
    // A warp so the cells are not a regular mesh: puffs bend, stretch and merge. (1.25 per km: 320 cells
    // per wrap, five periods of 64.)
    vec2 wp = vec2(noise3(vec3(u * 1.25, v * 1.25, 1.0), 64.0), noise3(vec3(u * 1.25, v * 1.25, 2.0), 64.0)) - 0.5;
    // Two sizes of puff: small ones (0.4 km, in loose rows across the wind) on larger heaps (1.3 km).
    float small = puffs(vec2(u * 2.5, v * 1.8) + wp * 0.9, 640.0);
    float big = puffs(vec2(u * 0.75, v * 0.6) + wp * 0.4, 192.0);
    // Where the deck is thick, thin or absent: broad patches (16 km) and smaller ones (4 km).
    float cov = noise3(vec3(u * 0.0625, v * 0.0625, 3.0), 16.0) - 0.5
              + (noise3(vec3(u * 0.25, v * 0.25, 7.0), 64.0) - 0.5) * 0.5;
    return vec4(small, big, cov * 1.6 - 0.3, mostLumps(vec2(u, v) * 4.0, BASE_KM * 4.0, (BASE_KM + THICK_KM) * 4.0));
}

// Signed cloud field at p (above 0 is cloud), in fractions of the deck's thickness. count 0 leaves out
// the fine detail (it adds at most about 0.5).
float field(vec3 p, float wind, float lod, int count) {
    float h = (p.z - BASE_KM) / THICK_KM;
    vec4 sh = shapeMap(p.xy, 0.0);
    // Each puff fades to its average where it is too small for the pixel: far off they merge into a sheet.
    vec2 pf = mix(vec2(PUFF_MEAN), max(sh.xy, 0.0), smoothstep(1.5, 3.0, vec2(0.4, 1.33) / lod));
    // How high this column's cloud reaches: a dome over each puff, so tops are rounded and bases flat.
    float top = (pf.x + pf.y) * 0.54 + sh.z;
    if (count > 0) {
        // Fine lumps that make the puffs' edges ragged (4 per km: 1024 per wrap, eight periods). They add at most
        // sh.w here: skip them clear of the cloud, where any value below 0 will do.
        if (top + sh.w * 0.9 < h) return -1.0;
        float u = dot(p.xy, ALONG) + wind;             // km along the wind
        float v = dot(p.xy, vec2(-ALONG.y, ALONG.x));  // km across it
        top += layers(vec3(u * 4.0, v * 4.0, p.z * 4.0), lod, count, 0.25) * 0.9;
    }
    return min(min(top - h, (h - 0.08) * 2.0), (0.97 - h) * 2.0);
}

float density(vec3 p, float wind, float lod, int count) {
    float h = (p.z - BASE_KM) / THICK_KM;
    if (h <= 0.0 || h >= 1.0) return 0.0;
    return clamp(field(p, wind, lod, count) * 10.0, 0.0, 1.0); // steep but continuous: crisp edges
}

// How deep inside the cloud p is, for lighting (keeps growing where the density is already full).
float depthAt(vec3 p, float wind, float lod, int count) {
    float h = (p.z - BASE_KM) / THICK_KM;
    if (h <= 0.0 || h >= 1.0) return 0.0;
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

    // Hazy sky: deeper khaki overhead, paler and warmer toward the horizon, a soft glow round the sun.
    vec3 zenith = vec3(0.66, 0.61, 0.40);
    vec3 horizon = vec3(0.86, 0.75, 0.58);
    vec3 sky = mix(horizon, zenith, pow(ep, 0.5));
    float glow = 0.45 * pow(max(mu, 0.0), 12.0) + 0.15 * pow(max(mu, 0.0), 3.0);
    sky = mix(sky, vec3(0.98, 0.93, 0.76), clamp(glow, 0.0, 1.0));
    vec3 col = sky;

    if (d.z > 0.015) {
        // High cirrus, drawn first (the deck passes in front of it). A thin sheet: long soft streaks, and
        // fine fibres along them where pixels are small enough to show them.
        float wHigh = mod(iTime * 0.003, PER);
        float tc = CIRRUS_KM / d.z;
        vec2 pc = d.xy * tc;
        vec2 a = vec2(dot(pc, ALONG), dot(pc, vec2(-ALONG.y, ALONG.x))) / 12.0;  // cells 12 km along
        // A slow bend so streaks curve and cross. 0.25 along: the wind's wrap of PER is 32, a whole period.
        a.y += (noise3(vec3(a.x * 0.25 + wHigh * 0.25, a.y * 0.4, 4.0), 32.0) - 0.5) * 0.8;
        float lodC = tc * pix / (12.0 * max(d.z, 0.06));     // cells one pixel covers here
        vec3 qc = vec3(a.x + wHigh, a.y * 5.0, 5.0);          // streaks 5x longer than wide
        float shape = layers(qc, lodC, 4, 1.0);
        // Fibres: very drawn-out fine noise, 6x longer than wide, faded where a pixel is too coarse for them.
        vec3 qf = vec3((a.x + wHigh) * 8.0, a.y * 48.0, 9.0);
        float fib = (noise3(qf, PER * 8.0) - 0.5) * smoothstep(0.08, 0.03, lodC * 8.0);
        float cir = smoothstep(0.06, 0.24, shape + fib * 0.18);
        cir *= smoothstep(0.015, 0.12, d.z);                  // sinks into the haze near the horizon
        // Ice cloud: brightest toward the sun (forward scattering), otherwise a pale veil over the sky.
        vec3 cirCol = mix(sky * 1.06, vec3(1.0, 0.97, 0.88), 0.35 + 0.5 * pow(max(mu, 0.0), 6.0));
        col = mix(col, cirCol, cir * 0.35);

        // The altocumulus deck, marched as a volume.
        float t0 = BASE_KM / d.z;
        if (t0 < 80.0) {
            float w = mod(iTime * 0.008, WRAP_KM);  // 8 m/s; wraps after 32000 s
            float t1 = min((BASE_KM + THICK_KM) / d.z, t0 + 16.0);

            // 1. Find where the cloud starts with long steps, puffs and patches only. The margin covers
            //    the most the fine detail can add, so no cloud is skipped.
            const int COARSE = 40;
            float dtC = max(0.03, (t1 - t0) / float(COARSE));
            float t = t0;
            float tHit = -1.0;
            for (int i = 0; i < COARSE; i++) {
                if (t > t1) break;
                if (field(d * t, w, max(dtC, t * pix * 1.5), 0) > -0.52) { tHit = max(t - dtC, t0); break; }
                t += dtC;
            }

            float T = 1.0;
            vec3 light = vec3(0.0);
            if (tHit >= 0.0) {
                // 2. March in with short steps that depend on distance only (or seams appear); detail is kept
                //    only where it is larger than the step and the pixel. No per-pixel jitter.
                float phase = mix(hg(mu, 0.5), hg(mu, -0.2), 0.3) * 0.45;
                vec3 sunCol = vec3(1.00, 0.90, 0.68) * 0.65; // warm afternoon sun through a dusty sky
                vec3 ambTop = vec3(0.56, 0.52, 0.37);        // khaki skylight on the tops
                vec3 ambBase = vec3(0.30, 0.28, 0.18);       // olive-brown undersides, lit by the mud below
                t = tHit;
                for (int i = 0; i < 48; i++) {
                    if (t > t1) break;
                    float dt = clamp(t * 0.004, 0.015, 0.08);
                    float lod = max(dt, t * pix * 1.5);
                    vec3 p = d * t;
                    float den = density(p, w, lod, 5);
                    if (den > 0.003) {
                        // Sun: one close sample with detail (lumps shade each other), then puffs only farther
                        // up. The sun is above the deck, so the undersides we see are lit through the whole
                        // puff: the last sample reaches its top, so big puffs shade and thin edges glow.
                        float od = depthAt(p + sun * 0.04, w, lod, 5) * 0.06
                                 + depthAt(p + sun * 0.15, w, max(lod, 0.05), 0) * 0.15
                                 + depthAt(p + sun * 0.35, w, max(lod, 0.05), 0) * 0.25;
                        float tau = od * SIGMA;
                        float sunLight = exp(-tau) * phase + 0.35 * exp(-tau * 0.4) * mix(1.0, phase, 0.5)
                                       + 0.12 * exp(-tau * 0.15);
                        float h = (p.z - BASE_KM) / THICK_KM;
                        // Skylight from above through the cloud overhead: thin parts glow, thick ones dim.
                        float up = depthAt(p + vec3(0.0, 0.0, 0.06), w, max(lod, 0.05), 0) * 0.1;
                        vec3 skyLight = vec3(0.30, 0.28, 0.19) * exp(-up * SIGMA * 0.5);
                        vec3 amb = mix(ambBase, ambTop * 0.6, smoothstep(0.0, 1.0, h)) + skyLight;
                        vec3 lum = sunCol * sunLight + amb;
                        float ext = exp(-den * SIGMA * dt);
                        light += T * (1.0 - ext) * lum;
                        T *= ext;
                        if (T < 0.02) break;
                    }
                    t += dt;
                }
            }
            float cover = 1.0 - T;
            vec3 cloud = light / max(cover, 1e-3);
            // Roll off bright parts by their brightest channel, so sunlit tops stay warm instead of white.
            float peak = max(cloud.r, max(cloud.g, cloud.b));
            cloud *= (peak > 0.85) ? (0.85 + (peak - 0.85) / (1.0 + (peak - 0.85) * 4.0)) / peak : 1.0;
            // Dust between the camera and the cloud: even overhead the cloud takes on some of the sky's
            // colour, and distant puffs sink into it.
            cloud = mix(sky, cloud, 0.8 * exp(-t0 / 18.0));
            col = mix(col, cloud, cover);
        }
    }

    // Horizon fog: the map's own haze in the last few degrees.
    // At the horizon itself the sky is the fog's colour, fading to its own over 12 degrees (d.z 0.208): the far
    // ground stands fully fogged right under the horizon, so any difference there showed as a hard line (over
    // 6 the side away from a sunset still read as a band).
    float fog = max(exp(-ep * 12.0) * uHorizonBlend, (1.0 - smoothstep(0.0, 0.208, d.z)) * min(uHorizonBlend * 4.0, 1.0));
    col = mix(col, uHazeColor, clamp(fog, 0.0, 1.0));
    gl_FragColor = vec4(col, uAlpha);
}
