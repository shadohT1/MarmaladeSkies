#version 120
// stock_marsdusk.frag
// MarmaladeSkies haze 45 29 16  (the horizon glow's average round the sky: the world's fog fades into it, not the map's)
// MarmaladeSkies rate 40  (slow clouds: 40 redraws a second look smooth at Speed 1, fewer at lower speeds)
// MarmaladeSkies shapes 2  (layers of shapes() below, which the plugin draws into a map once per redraw)
// MarmaladeSkies light -0.840 -0.392 0.375  140 108 76  36 28 22  (sun dir, sun RGB, ambient RGB for world lighting)
// Drawn at full resolution: at half, the fine cloud detail shimmered whenever the view moved.
// HD sky inspired by Tribes' marsdusk (Strung Out): a smoky Mars dusk. A broken deck of grey-brown
// cloud covers the sky; low in the south-east the sun breaks through in a bright cream glow, its light
// silvering the edges round it, and the far side glows orange-brown. Black below the deck's far edge.
// Original work for MarmaladeSkies; only the stock sky's palette and layout are borrowed. Layout from
// in-game shots on Strung Out: the glow centred about heading 115, 20 degrees up; cream breaks near
// heading 190, orange cloud from 230 to 300; dark below about 8 degrees.
// Cloud engine from stock_marsdaycloud and stock_nitesky (puffs on a lattice that wraps with the
// wind, turned noise octaves, a two-stage march, lighting from cloud depth).

uniform float iTime;
uniform float uAlpha;
uniform vec3 uHazeColor;
uniform float uHorizonBlend;
varying vec3 vRay;

const float PI = 3.14159265;
const float SUN_HEADING = 115.0;  // degrees; a camera at heading h faces (-sin h, cos h)
const float SUN_EL = 22.0;        // degrees up, behind the cloud
const vec3 SUN_DIR = vec3(-0.840314, -0.391845, 0.374607);  // from the heading and elevation

const float PER = 128.0;     // value noise repeats every PER cells
const float WRAP_KM = 256.0; // the wind wraps here: a whole number of periods of every cloud pattern
const float BASE_KM = 1.6;   // deck bottom and thickness, in km above the camera
const float THICK_KM = 0.7;
const float SIGMA_VIEW = 14.0;  // extinction per km at full density; soft, smoky edges
const float SIGMA = 14.0;
const float PUFF_MEAN = 0.62;   // the puffs' average: far puffs smaller than a pixel fade to it
const vec2 ALONG = vec2(0.6, -0.8);  // the wind's direction
const float COVER = 0.2;     // a broken deck: masses with breaks between
// The heaps are drawn twice the day decks' size (the deck keeps its height), so they spread into broad,
// flat masses of smoke instead of cumulus puffs.
const float FS = 0.5;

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

// The deck's big shapes at p, km from the camera: heaps, lumps, cover and the afterglow's patches. Layer 1 holds the
// broadest lumps' noise at the four heights where it bends; between those it blends smoothly. None of it depends on the
// height, so the plugin draws it once per redraw into a map that shapeMap() reads.
#ifndef MARMALADE_SHAPES
#define shapeMap shapes
#endif
vec4 shapes(vec2 p, float layer) {
    float u = dot(p * FS, ALONG) + mod(iTime * 0.004, WRAP_KM);  // pattern km along the wind
    float v = dot(p * FS, vec2(-ALONG.y, ALONG.x));              // across it
    if (layer > 0.5) {
        vec2 q = vec2(u, v) * 2.0;
        return vec4(noise128(vec3(q, 3.0)), noise128(vec3(q, 4.0)), noise128(vec3(q, 5.0)), noise128(vec3(q, 6.0))) * 8.0 - 4.0;
    }
    vec2 wp = vec2(noise3(vec3(u * 0.5, v * 0.5, 1.0), 64.0), noise3(vec3(u * 0.5, v * 0.5, 2.0), 64.0)) - 0.5;
    // Heaps (4 by 3.3 km) carrying smaller lumps (1.6 by 1.25 km). Drawn out a little along the wind, toward the
    // stock sky's streaks (64 and 160 per wrap).
    float big = puffs(vec2(u * 0.25, v * 0.3) + wp * 0.5, 64.0);
    float med = puffs(vec2(u * 0.625, v * 0.8) + wp * 0.9, 160.0);
    // Where the deck is thick, broken or open: broad patches (16 km) and smaller ones (4 km).
    float cov = noise3(vec3(u * 0.0625, v * 0.0625, 3.0), 16.0) - 0.5
              + (noise3(vec3(u * 0.25, v * 0.25, 7.0), 64.0) - 0.5) * 0.5;
    return vec4(big, med, cov, noise3(vec3(u, v, 9.0), 256.0));
}

// Signed cloud field at p (above 0 is cloud), in fractions of the deck's thickness. count 0 leaves out
// the fine detail (it adds at most about 0.85).
float field(vec3 p, float wind, float lod, int count) {
    float h = (p.z - BASE_KM) / THICK_KM;
    // More cloud toward the sun, thinned to a veil in density(): the stock sky's glow is lit haze.
    float clear = smoothstep(0.8, 0.97, dot(normalize(p), SUN_DIR));
    lod *= FS;
    vec4 sh = shapeMap(p.xy, 0.0);
    // Each puff fades to its average where it is too small.
    vec2 pf = mix(vec2(PUFF_MEAN), sqrt(max(sh.xy, 0.0)), smoothstep(1.5, 3.0, vec2(2.67, 1.0) / lod));
    float top = pf.x * 0.49 + pf.y * 0.35 + sh.z * 1.4 + COVER + clear * 0.35;
    float lid = (0.97 - h) * 2.0;
    // Cauliflower lumps on the edges and undersides (2 per km: four periods per wrap).
    float detail = 0.0;
    if (count > 0) {
        vec4 n = shapeMap(p.xy, 1.0);
        vec3 s = smoothstep(vec3(3.0, 4.0, 5.0), vec3(4.0, 5.0, 6.0), vec3(p.z * 2.0));
        detail = 0.5 * smoothstep(1.5, 3.0, 0.5 / lod) * (abs(mix(mix(mix(n.x, n.y, s.x), n.z, s.y), n.w, s.z)) * 0.25 - 0.5);
        // The finer ones stay within 0.327 of 0. Skip them where they cannot matter: clear of the cloud, where any value
        // below 0 will do, and where the deck's lid decides.
        if (min(top + (detail + 0.327) * 0.75 - h, h - 0.25 + (detail + 0.327) * 0.3) < 0.0) return -1.0;
        if (min(top + (detail - 0.327) * 0.75 - h, (h - 0.25 + (detail - 0.327) * 0.3) * 2.0) > lid) return lid;
        float u = dot(p.xy * FS, ALONG) + wind;             // pattern km along the wind
        float v = dot(p.xy * FS, vec2(-ALONG.y, ALONG.x));  // across it
        detail += finer(vec3(u * 2.0, v * 2.0, p.z * 2.0), lod, 0.5);
    }
    top += detail * 0.75;
    float base = 0.25 - detail * 0.3;
    return min(min(top - h, (h - base) * 2.0), lid);
}

float density(vec3 p, float wind, float lod, int count, float sharp) {
    float h = (p.z - BASE_KM) / THICK_KM;
    if (h <= 0.076 || h >= 0.97) return 0.0;  // field() is below 0 there
    float f = field(p, wind, lod, count);
    // Toward the sun the cloud thins to a veil, so the glow shows through it: the stock sky's bright
    // patch. (Thick there, the cloud stood as dark silhouettes with silver edges.)
    float veil = 1.0 - 0.75 * smoothstep(0.82, 0.97, dot(normalize(p), SUN_DIR));
    return veil * clamp(min(f * sharp, min((h - 0.05) * 20.0, (0.97 - h) * 20.0)), 0.0, 1.0);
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
    float el = degrees(asin(clamp(d.z, -1.0, 1.0)));
    float hd = atan(-d.x, d.y);
    float dh = mod(hd - radians(SUN_HEADING) + PI, 2.0 * PI) - PI;  // heading from the sun, -PI..PI
    float hs = radians(SUN_HEADING);
    float se = radians(SUN_EL);
    vec3 sunDir = SUN_DIR;
    float mu = dot(d, sunDir);
    float ang = degrees(acos(clamp(mu, -1.0, 1.0)));
    float away = smoothstep(0.3, 2.4, abs(dh));     // 0 toward the sun, 1 facing away
    // The dusk murk the far deck sinks into and the horizon fades to: dark, warm cream toward the sun, a
    // faint orange afterglow on the far side. The fog (this sky's haze tag) is its average; it was black
    // here, which left the fog black under a sunlit sky.
    vec3 murk = vec3(0.03, 0.025, 0.022) + vec3(0.30, 0.20, 0.11) * pow(0.5 + 0.5 * cos(dh), 3.0)
              + vec3(0.09, 0.045, 0.014) * away;

    // The sky behind the deck: dark smoke grey, a cream glow round the hidden sun, warmer low down.
    vec3 col = mix(vec3(0.045, 0.04, 0.038), vec3(0.02, 0.018, 0.018), smoothstep(10.0, 50.0, el));
    col += vec3(1.0, 0.88, 0.68) * (exp(-ang / 15.0) * 0.7 + exp(-ang / 30.0) * 0.25);
    col += vec3(0.45, 0.3, 0.15) * exp(-ang / 50.0) * 0.12;
    col += vec3(0.35, 0.17, 0.05) * away * exp(-max(el - 15.0, 0.0) / 20.0) * 0.12;

    float t0 = BASE_KM / max(d.z, 1e-4);
    float t1 = min((BASE_KM + THICK_KM) / max(d.z, 1e-4), t0 + 16.0);
    if (d.z > 0.03) {
        float wc = mod(iTime * 0.004, WRAP_KM);   // 4 m/s; wraps after 64000 s
        vec3 L = sunDir;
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
            float phase = mix(hg(mu, 0.6), hg(mu, -0.2), 0.3) * 0.45;
            // The sun burning through the smoke: a narrow forward lobe, the glow's bright core.
            float core = hg(mu, 0.85) * 0.1;
            // Sunlight: cream, dimmer on the far side.
            vec3 sunC = mix(vec3(0.85, 0.7, 0.55), vec3(1.0, 0.9, 0.72), exp(-ang / 25.0)) * 2.7 * mix(1.0, 0.3, away);
            // Smoke-grey skylight; the far side's orange comes from the afterglow patches below.
            vec3 amb = vec3(0.075, 0.072, 0.07);
            tc = tHit;
            for (int i = 0; i < 48; i++) {
                if (tc > t1) break;
                float dt = clamp(tc * 0.004, 0.02, 0.08);
                float lod = max(dt, tc * pix * 1.5);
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
                                   + 0.03 * exp(-tau * 0.15) + exp(-tau * 0.2) * core;
                    float h = (p.z - BASE_KM) / THICK_KM;
                    // On the far side the afterglow lights patches of the cloud orange (1 pattern km,
                    // 2 km across, moving with the wind; 256 to the wrap; 4 km patches covered it in one
                    // flat wash). Skylight and orange fade into thick cloud,
                    // so the cloud keeps its shape rather than standing as a flat fill.
                    float glowPatch = smoothstep(0.5, 0.8, shapeMap(p.xy, 0.0).w);
                    float thin = exp(-tau * 0.25);
                    vec3 lum = sunC * sunLight + amb * mix(0.6, 1.0, h) * mix(0.4, 1.0, thin)
                             + vec3(1.0, 0.45, 0.08) * 1.3 * glowPatch * away * thin * smoothstep(50.0, 30.0, el);
                    float ext = exp(-den * SIGMA_VIEW * dt);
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
        // Far parts of the deck sink into the dusk murk.
        cloud = mix(murk, cloud, exp(-t0 / 14.0));
        col = mix(col, cloud, cover);
    }

    // The murk below the deck's far edge; below the horizon it dims slowly: no hard line.
    col = mix(murk * smoothstep(-12.0, 0.0, el), col, smoothstep(2.0, 11.0, el));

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
