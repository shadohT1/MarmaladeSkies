#version 120
// stock_litesky.frag
// MarmaladeSkies haze 192 214 212  (the clear horizon's colour: the world's fog fades into it, not the map's)
// MarmaladeSkies rate 40  (slow clouds: 40 redraws a second look smooth at Speed 1, fewer at lower speeds)
// MarmaladeSkies shapes 3  (layers of shapes() below, which the plugin draws into a map once per redraw)
// MarmaladeSkies light 0.501 0.622 0.602  184 179 170  54 67 71  (sun dir, sun RGB, ambient RGB for world lighting)
// Drawn at full resolution: at half, the fine cloud detail shimmered whenever the view moved.
// HD sky inspired by Tribes' litesky (lushWorld, 29 maps): a pale teal day with a broken stratocumulus deck,
// marched as a volume (sunlit tops, grey bases, rows thinning into haze at the horizon).
// Original work for MarmaladeSkies; only the stock sky's palette is borrowed.

uniform float iTime;
uniform float uAlpha;
uniform vec3 uHazeColor;
uniform float uHorizonBlend;

varying vec3 vRay;

const float PER = 32.0;      // noise repeats every PER cells (80 km), and the wind wraps by whole periods
const float BASE_KM = 1.8;   // cloud deck bottom and thickness, in km above the camera
const float THICK_KM = 1.2;
const float SIGMA = 14.0;    // extinction per km at full density
const float COVER = 0.60;    // share of the sky the deck covers
const vec3 SUN = vec3(0.50, 0.62, 0.60); // normalised below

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

// The deck's shape is three broad octaves of noise. Each is a smooth blend between horizontal planes of its lattice, and the
// deck spans only three planes of each: heights 0 to 2, 4 to 6 and 4 to 6. What lies on a plane does not depend on the
// height, so the plugin draws them once per redraw into a map that shapeMap() reads: one plane of each octave per layer.
#ifndef MARMALADE_SHAPES
#define shapeMap shapes
#endif
vec4 shapes(vec2 p, float layer) {
    vec2 q = p * 0.27 + vec2(mod(iTime * 0.004, PER), 0.0); // the same both ways: a stretch shows as streaks at 120 deg FOV
    // Octave scales are exact powers of two so every octave tiles with the wind's wrap.
    return vec4(0.55 * noise3(vec3(q, layer), PER), 0.30 * noise3(vec3(q * 2.0 + vec2(5.1, 1.7), layer + 4.0), PER * 2.0),
                0.15 * noise3(vec3(q * 4.0 + vec2(2.3, 7.9), layer + 4.0), PER * 4.0), 0.5) * 8.0 - 4.0;
}

// The three broad octaves at p, 0 to 1.
float broad(vec3 p) {
    // Heights above each middle plane. (The third octave's lowest plane lies a hair above the deck's base: hold it there.)
    vec3 z = max(vec3(0.4, 0.8, 1.6) * p.z - vec3(1.0, 1.7, 3.9), -1.0);
    vec3 f = fract(z);
    f = f * f * (3.0 - 2.0 * f);
    vec3 above = step(0.0, z);
    vec3 low = (1.0 - f) * (1.0 - above), high = f * above;
    return (dot(shapeMap(p.xy, 0.0).xyz, low) + dot(shapeMap(p.xy, 1.0).xyz, 1.0 - low - high)
            + dot(shapeMap(p.xy, 2.0).xyz, high)) * 0.125 + 1.5;
}

// Cloud density at p (km). Cheap shape first; the billow detail only where there is cloud.
// detail < 0: shape only (light samples). 0: billows. Up to 1: plus finer octaves, for clouds near the camera.
// A noise octave of cell size c (km), faded to its mean where one pixel covers more than about a cell (fp, km). Near
// the horizon a pixel spans hundreds of metres of deck, and billows finer than that aliased into torn streaks that
// crawled as the clouds moved. The fade starts late, so the lumps the user accepted stay wherever they can show.
float lod(float n, float c, float fp) {
    return mix(0.5, n, 1.0 - smoothstep(0.5, 2.0, fp / c));
}

float density(vec3 p, vec3 wind, float detail, float fp) {
    float h = (p.z - BASE_KM) / THICK_KM;
    if (h < 0.0 || h > 1.0) return 0.0;
    // Flat bases, rounded tops: higher in the deck needs denser cloud.
    float d = broad(p) - (1.0 - COVER) - h * 0.28 - (1.0 - smoothstep(0.0, 0.12, h)) * 0.25;
    // The billows below can add up to about 0.17, so they are skipped only where they cannot reach 0: skipping
    // them from d <= 0 made density jump from 0 to full there, and drifting edges popped in game.
    if (d <= -0.17 || detail < 0.0) return clamp(d * 6.0, 0.0, 1.0);
    vec3 r = (p * vec3(0.27, 0.27, 0.4) + wind) * 16.0 + wind * 16.0; // billows move twice as fast as the deck: they churn
    const float CELL = 1.0 / (0.27 * 16.0); // one billow cell, km (~230 m)
    float billow = 0.6 * lod(noise3(r, PER * 16.0), CELL, fp)
                 + 0.4 * lod(noise3(r * 2.0 + vec3(3.7, 9.2, 4.4), PER * 32.0), CELL * 0.5, fp);
    if (detail > 0.0) // ~60 m and ~30 m lumps; still powers of two, so they wrap with the wind too
        billow += detail * (0.6 * lod(noise3(r * 4.0 + vec3(8.3, 2.9, 6.1), PER * 64.0), CELL * 0.25, fp)
                          + 0.4 * lod(noise3(r * 8.0 + vec3(1.9, 5.5, 7.7), PER * 128.0), CELL * 0.125, fp) - 0.5) * 0.5;
    // Billows cut into the shape; the steep ramp keeps their edges crisp.
    d -= (billow - 0.3) * 0.3;
    return clamp(d * 12.0, 0.0, 1.0);
}

float hg(float mu, float g) {
    float g2 = g * g;
    return (1.0 - g2) / pow(1.0 + g2 - 2.0 * g * mu, 1.5); // times 4 pi: averages to 1
}

void main() {
    vec3 d = normalize(vRay);
    vec3 sun = normalize(SUN);
    float mu = dot(d, sun);
    float ep = max(d.z, 0.0);

    // Clear sky: pale haze low, teal overhead, a soft bright aureole round the sun.
    vec3 horizon = vec3(0.79, 0.87, 0.85); // mint haze
    vec3 zenith = vec3(0.48, 0.62, 0.69); // near the stock fill colour (162, 186, 194), a little deeper
    vec3 sky = mix(horizon, zenith, pow(ep, 0.5));
    float glow = 0.6 * pow(max(mu, 0.0), 64.0) + 0.15 * pow(max(mu, 0.0), 6.0);
    sky = mix(sky, vec3(1.0, 0.98, 0.95), clamp(glow, 0.0, 1.0)); // neutral aureole, not a cyan disc

    vec3 col = sky;
    float t0 = BASE_KM / max(d.z, 1e-4);
    if (d.z > 0.035 && t0 < 40.0) {
        vec3 wind = vec3(mod(iTime * 0.004, PER), 0.0, 0.0);
        float t1 = min((BASE_KM + THICK_KM) / d.z, t0 + 14.0);
        const int STEPS = 36;
        float dt = (t1 - t0) / float(STEPS);
        // No per-pixel jitter: the sky is drawn at reduced resolution and scaled up, where jitter showed as
        // grain on every cloud edge (and the game's sharpening amplified it). Without it no step bands showed.
        float t = t0 + dt * 0.5;
        float phase = mix(hg(mu, 0.45), hg(mu, -0.2), 0.35);
        vec3 sunCol = vec3(1.00, 0.97, 0.92) * 1.35;
        vec3 ambTop = vec3(0.46, 0.57, 0.60); // sky light: kept low so the sun's relief shows; litesky's
        vec3 ambBase = vec3(0.22, 0.28, 0.30); // teal slate lives in the shadows
        float T = 1.0;
        vec3 light = vec3(0.0);
        // One pixel's footprint on the deck per km of distance, stretched part way (square root) toward the grazing angle's
        // full stretch. The angle is fixed (two centre pixels of 1920 px at 120 deg FOV; the user checked it at full
        // resolution, where the torn streaks near the horizon stayed gone): measured with fwidth it
        // followed the cached view, which widens while the player turns, and the screen position (corners cover less), so
        // the whole sky's detail shimmered in play. Other resolutions, FOVs or qualities get a stable but mis-sized fade.
        const float PIX = 0.0051;
        float pa = PIX / sqrt(max(d.z, 0.02));
        for (int i = 0; i < STEPS; i++) {
            vec3 p = d * t;
            float fp = t * pa;
            float den = density(p, wind, clamp(1.6 - t * 0.25, 0.0, 1.0), fp); // fine lumps within ~4-6 km
            if (den > 0.005) {
                // The nearest light sample carries the billows, so shadows (and the bases) get fine structure.
                float od = density(p + sun * 0.06, wind, 0.0, fp);
                for (int j = 1; j < 3; j++) od += density(p + sun * (0.12 + 0.28 * float(j)), wind, -1.0, fp);
                // Multiple scattering, approximated by octaves that see less shadow and a flatter phase.
                float tau = od * SIGMA * 0.30;
                float sunLight = exp(-tau) * phase + 0.7 * exp(-tau * 0.4) * mix(1.0, phase, 0.5)
                               + 0.4 * exp(-tau * 0.15);
                float h = (p.z - BASE_KM) / THICK_KM;
                vec3 lum = sunCol * sunLight + mix(ambBase, ambTop, h);
                float ext = exp(-den * SIGMA * dt);
                light += T * (1.0 - ext) * lum;
                T *= ext;
                if (T < 0.02) break;
            }
            t += dt;
        }
        // Aerial perspective: far clouds lose contrast into the horizon haze.
        float cover = 1.0 - T;
        vec3 cloud = light / max(cover, 1e-3);
        cloud = cloud / (1.0 + max(cloud - 0.9, 0.0)); // roll off highlights instead of clipping
        float fade = exp(-t0 / 24.0);
        cloud = mix(horizon, cloud, fade);
        col = mix(sky, cloud, cover * mix(0.7, 1.0, fade));
    }

    // At the horizon itself the sky is the fog's colour, fading to its own over 12 degrees (d.z 0.208): the far
    // ground stands fully fogged right under the horizon, so any difference there showed as a hard line (over
    // 6 the side away from a sunset still read as a band).
    float fog = max(exp(-ep * 6.5) * uHorizonBlend, (1.0 - smoothstep(0.0, 0.208, d.z)) * min(uHorizonBlend * 4.0, 1.0));
    col = mix(col, uHazeColor, clamp(fog, 0.0, 1.0));
    gl_FragColor = vec4(col, uAlpha);
}
