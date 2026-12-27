#version 120
// stock_aliensky_cloudyday.frag
// MarmaladeSkies haze 217 210 185  (the clear horizon's colour: the world's fog fades into it, not the map's)
// MarmaladeSkies rate 10  (slow clouds: 10 redraws a second look smooth at Speed 1, fewer at lower speeds)
// MarmaladeSkies shapes 2  (layers of shapes() below, which the plugin draws into a map once per redraw)
// MarmaladeSkies light -0.610 -0.783 0.122  170 146 105  56 59 62  (sun dir, sun RGB, ambient RGB for world lighting)
// Drawn at full resolution: at half, the fine cloud detail shimmered whenever the view moved.
// HD sky inspired by Tribes' aliensky_cloudyday (alienWorld, 6 maps): a dark, broken deck that ends several
// kilometres off, so a low sun shines in under its edge: a bright warm break over a tan horizon, pale blue
// gaps with sunlit edges, and thinner, brighter cloud toward the break.
// Original work for MarmaladeSkies; only the stock sky's palette and layout are borrowed.

uniform float iTime;
uniform float uAlpha;
uniform vec3 uHazeColor;
uniform float uHorizonBlend;
varying vec3 vRay;

const float PER = 128.0;     // noise repeats every PER cells, and the wind wraps by whole periods
const float FREQ = 0.7;      // noise cells per km: the largest shapes are 1.4 km across
const float BASE_KM = 2.0;   // deck bottom and thickness, in km above the camera
const float THICK_KM = 1.0;
const float SIGMA = 15.0;    // extinction per km at full density
// Horizontal direction of the clear break: where the stock texture is brightest, about game heading 135
// (a camera at heading h faces (-sin h, cos h)).
const vec2 BREAK_DIR = vec2(-0.70711, -0.70711);
const float EDGE_KM = 8.0;   // the deck ends this far toward the break
const vec3 SUN = vec3(-0.60, -0.77, 0.12); // low sun just above the break; normalised below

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
// finer), so no two layers share a grid and nothing looks blocky. Whole numbers keep the loop: the wind's
// wrap of (PER, -PER) becomes a whole number of periods in every layer. Layers smaller than about twice
// lod (km) fade out smoothly; the weights only ever fall, so stopping early never changes the result.
// broad() below has the two broadest layers; these are the four after them, so the first is turned twice.
float finer(vec3 q, float lod) {
    q = vec3(3.0 * q.x - 4.0 * q.y, 4.0 * q.x + 3.0 * q.y, q.z * 5.0) + vec3(20.0, 110.0, 17.15117);
    float v = 0.0;
    float amp = 0.18;
    float cell = 0.2 / FREQ;
    for (int k = 0; k < 4; k++) {
        float w = smoothstep(1.5, 3.0, cell / lod);
        if (w <= 0.0) break;
        v += amp * w * (noise128(q) - 0.5);
        q = vec3(2.0 * q.x - q.y, q.x + 2.0 * q.y, q.z * 2.23607) + vec3(17.0, 31.0, 5.3);
        amp *= 0.6;   // finer layers stay fairly strong: they are the detail seen from below
        cell *= 0.44721;
    }
    return v;
}

// How much of the sky the deck covers at p: most of it, ending in a ragged edge toward the break.
// The edge wanders by a few km (slow noise, fixed in place so the break never moves away).
float coverAt(vec2 p) {
    float along = dot(p, BREAK_DIR) + (noise3(vec3(p * 0.12, 7.0), 64.0) - 0.5) * 7.0;
    return mix(0.72, 0.25, smoothstep(EDGE_KM - 2.0, EDGE_KM + 3.0, along));
}

// The two broadest layers of noise are smooth blends between horizontal planes of their lattices, and the deck spans only
// three planes of each: heights 1 to 3 and 8 to 10. What lies on a plane does not depend on the height, so the plugin draws
// the planes, with the cover added to the first three, once per redraw into a map that shapeMap() reads.
#ifndef MARMALADE_SHAPES
#define shapeMap shapes
#endif
vec4 shapes(vec2 p, float layer) {
    float wind = mod(iTime * 0.002, PER);
    vec2 q = p * FREQ + vec2(wind, -wind);
    vec2 q2 = vec2(2.0 * q.x - q.y, q.x + 2.0 * q.y) + vec2(17.0, 31.0);
    if (layer > 0.5) return vec4(noise128(vec3(q2, 9.0)), noise128(vec3(q2, 10.0)), 0.5, 0.5) * 0.3 - 0.15;
    return vec4(vec3(noise128(vec3(q, 1.0)), noise128(vec3(q, 2.0)), noise128(vec3(q, 3.0))) * 0.5 - 0.25 + coverAt(p),
                noise128(vec3(q2, 8.0)) * 0.3 - 0.15);
}

// The cover and the two broadest layers at p.
float broad(vec3 p) {
    vec4 a = shapeMap(p.xy, 0.0), b = shapeMap(p.xy, 1.0);
    vec2 z = vec2(p.z * FREQ - 2.0, p.z * FREQ * 2.23607 + 5.3 - 9.0);  // above the middle planes
    vec2 f = fract(z);
    f = f * f * (3.0 - 2.0 * f);
    return (z.x < 0.0 ? mix(a.x, a.y, f.x) : mix(a.y, a.z, f.x)) + (z.y < 0.0 ? mix(a.w, b.x, f.y) : mix(b.x, b.y, f.y));
}

// Signed cloud field at p: above 0 is cloud. count 2 gives the large shapes only.
float field(vec3 p, vec3 wind, float lod, int count) {
    float h = (p.z - BASE_KM) / THICK_KM;
    // Flat-ish base, rounded tops. At h = 0 and 1 the field is below 0 whatever the noise, so the
    // density reaches the deck's limits at zero: no hard surface for the steps to slice.
    float prof = smoothstep(0.0, 0.25, h) * (1.0 - smoothstep(0.45, 1.0, h));
    float v = broad(p) - 0.5 - (1.0 - prof) * 0.8;
    // The finer layers add at most 0.196. Skip them clear of the cloud, where any value below 0 will do.
    if (count > 2 && v > -0.196) v += finer(p * FREQ + wind, lod);
    return v;
}

float density(vec3 p, vec3 wind, float lod, int count) {
    float h = (p.z - BASE_KM) / THICK_KM;
    if (h <= 0.0 || h >= 1.0) return 0.0;
    // A steep but continuous ramp: cloud edges about 200 m deep, crisp enough for the finer layers to show.
    return clamp(field(p, wind, lod, count) * 12.0, 0.0, 1.0);
}

// How deep inside the cloud p is, for lighting. The steep ramp above makes most of the cloud full density,
// which would shade every part the same; this keeps growing inside, so thick and thin parts light differently.
float depthAt(vec3 p, vec3 wind, float lod, int count) {
    float h = (p.z - BASE_KM) / THICK_KM;
    if (h <= 0.0 || h >= 1.0) return 0.0;
    return max(field(p, wind, lod, count) * 3.0, 0.0);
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

    // Clear sky (seen in the break and the gaps): warm cream low, pale blue above, a broad glow round the sun.
    vec3 horizon = vec3(0.92, 0.86, 0.72);
    vec3 zenith = vec3(0.46, 0.64, 0.80);
    vec3 sky = mix(horizon, zenith, pow(ep, 0.45));
    float glow = 0.75 * pow(max(mu, 0.0), 24.0) + 0.3 * pow(max(mu, 0.0), 4.0);
    sky = mix(sky, vec3(1.0, 0.95, 0.82), clamp(glow, 0.0, 1.0));

    vec3 col = sky;
    float t0 = BASE_KM / max(d.z, 1e-4);
    if (d.z > 0.015 && t0 < 70.0) {
        // Drifts along the edge, so the break stays put. Both parts wrap at PER together: no jump.
        float w = mod(iTime * 0.002, PER);
        vec3 wind = vec3(w, -w, 0.0);
        float t1 = min((BASE_KM + THICK_KM) / d.z, t0 + 16.0);

        // 1. Find where the cloud starts with long steps and the large shapes only. The margin covers
        //    the most the finer layers can add, so no cloud is skipped.
        const int COARSE = 40;
        float dtC = max(0.08, (t1 - t0) / float(COARSE));
        float t = t0;
        float tHit = -1.0;
        for (int i = 0; i < COARSE; i++) {
            if (t > t1) break;
            if (field(d * t, wind, 1.0, 2) > -0.21) { tHit = max(t - dtC, t0); break; }
            t += dtC;
        }

        float T = 1.0;
        vec3 light = vec3(0.0);
        if (tHit >= 0.0) {
            // 2. Step back one long step and march in with short steps: 20 m near, growing with distance
            //    up to 80 m. Detail is kept only where it is larger than the step and the pixel, so the
            //    cloud stays crisp at any distance without seams or speckle. No per-pixel jitter: it
            //    shows as grain once the view is scaled up.
            float phase = mix(hg(mu, 0.5), hg(mu, -0.2), 0.3);
            vec3 sunCol = vec3(1.00, 0.86, 0.62) * 1.8; // low sun: warm
            vec3 ambTop = vec3(0.62, 0.62, 0.60);
            vec3 ambBase = vec3(0.16, 0.16, 0.16);    // the deck's underside, lit only by the ground and the break
            t = tHit;
            for (int i = 0; i < 48; i++) {
                if (t > t1) break;
                float dt = clamp(t * 0.005, 0.02, 0.08);
                float lod = max(dt, t * pix * 1.5);
                vec3 p = d * t;
                float den = density(p, wind, lod, 6);
                if (den > 0.003) {
                    // Sun: one close sample with detail (lumps shade each other), then two farther, large shapes only.
                    float od = depthAt(p + sun * 0.08, wind, lod, 6) * 0.16
                             + depthAt(p + sun * 0.45, wind, 1.0, 2) * 0.6
                             // The low sun crosses kilometres of deck: away from the break it is in shade.
                             + depthAt(p + sun * 2.0, wind, 1.0, 2) * 2.0;
                    float tau = od * SIGMA;
                    float sunLight = exp(-tau) * phase + 0.6 * exp(-tau * 0.4) * mix(1.0, phase, 0.5)
                                   + 0.3 * exp(-tau * 0.15);
                    float h = (p.z - BASE_KM) / THICK_KM;
                    // Under the deck the ground and the break light the base a little, more near the edge.
                    float edge = smoothstep(EDGE_KM - 5.0, EDGE_KM + 1.0, dot(p.xy, BREAK_DIR));
                    // Daylight from above through the cloud overhead: thin patches and the lumps' tops glow,
                    // the hollows between lumps and thick parts stay dark. This is the underside's relief.
                    float up = depthAt(p + vec3(0.0, 0.0, 0.08), wind, lod, 6) * 0.16
                             + depthAt(p + vec3(0.0, 0.0, 0.35), wind, 1.0, 2) * 0.5;
                    vec3 skyLight = vec3(0.56, 0.58, 0.62) * exp(-up * SIGMA * 0.5);
                    vec3 amb = mix(ambBase, ambTop * 0.5, smoothstep(0.0, 1.0, h)) + skyLight
                             + vec3(0.20, 0.17, 0.12) * edge * (1.0 - h);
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
        cloud = cloud / (1.0 + max(cloud - 0.9, 0.0));
        float fade = exp(-t0 / 40.0);
        cloud = mix(horizon * 0.8, cloud, fade);
        col = mix(sky, cloud, cover * mix(0.75, 1.0, fade));
    }

    // Horizon fog, kept to the last few degrees: the break sits just above it.
    // At the horizon itself the sky is the fog's colour, fading to its own over 12 degrees (d.z 0.208): the far
    // ground stands fully fogged right under the horizon, so any difference there showed as a hard line (over
    // 6 the side away from a sunset still read as a band).
    float fog = max(exp(-ep * 14.0) * uHorizonBlend, (1.0 - smoothstep(0.0, 0.208, d.z)) * min(uHorizonBlend * 4.0, 1.0));
    col = mix(col, uHazeColor, clamp(fog, 0.0, 1.0));
    gl_FragColor = vec4(col, uAlpha);
}
