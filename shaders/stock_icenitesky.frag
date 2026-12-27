#version 120
// stock_icenitesky.frag
// MarmaladeSkies haze 13 31 44  (the clear horizon's colour: the world's fog fades into it, not the map's)
// MarmaladeSkies rate 10  (slow clouds: 10 redraws a second look smooth at Speed 1, fewer at lower speeds)
// MarmaladeSkies shapes 1  (layers of shapes() below, which the plugin draws into a map once per redraw)
// MarmaladeSkies light 0.000 0.000 1.000  58 104 92  24 38 48  (aurora dir, light RGB, ambient RGB for world lighting)
// Drawn at full resolution: at half, the fine detail shimmered whenever the view moved.
// HD sky inspired by Tribes' icenitesky (Acrophobia, Northern Lights, Dark Aurora, Night Slide): a
// clear polar night, deep navy overhead and
// teal near the horizon, with stars, and aurora curtains winding across it. Each curtain is a thin
// folded sheet of light hanging 100 to 260 km up: a sharp green lower edge with a faint pink fringe,
// rays rising from it and fading into dim red-purple at the top, brightest where a fold is seen edge-on.
// Original work for MarmaladeSkies; only the stock sky's palette and mood are borrowed.

uniform float iTime;
uniform float uAlpha;
uniform vec3 uHazeColor;
uniform float uHorizonBlend;
varying vec3 vRay;

const float PER = 128.0;   // every noise lattice repeats every PER cells; aurora time wraps by whole periods
const float A_BOT = 100.0; // the aurora's altitudes, km
const float A_TOP = 260.0;
const int STEPS = 40;      // altitude slices the view ray is sampled at
const float R_MAX = 1400.0; // km: farther than this the curtains are below the curve of the Earth

float hash3(vec3 c) {
    vec3 p = fract(c * vec3(0.1031, 0.1030, 0.0973));
    p += dot(p, p.yxz + 33.33);
    return fract((p.x + p.y) * p.z);
}

// erf, to within 0.0002 (Winitzki's approximation).
float erfA(float x) {
    float x2 = x * x;
    float a = 0.147;
    return sign(x) * sqrt(1.0 - exp(-x2 * (1.2732 + a * x2) / (1.0 + a * x2)));
}

// 2D value noise, lattice repeating every PER cells; seed picks an independent pattern.
float noise2(vec2 x, float seed) {
    vec2 i = floor(x);
    vec2 f = fract(x);
    f = f * f * (3.0 - 2.0 * f);
    float a = hash3(vec3(mod(i, PER), seed));
    float b = hash3(vec3(mod(i + vec2(1.0, 0.0), PER), seed));
    float c = hash3(vec3(mod(i + vec2(0.0, 1.0), PER), seed));
    float d = hash3(vec3(mod(i + vec2(1.0, 1.0), PER), seed));
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}

// How far the three curtains bend, x km east: the same at every height, so the plugin draws it once per redraw into a map
// that shapeMap() reads. The map is a plane, and the bends depend on x alone, so it is shared out in six sectors: each
// curtain's eastern half and then its western, with x running outwards.
#ifndef MARMALADE_SHAPES
#define shapeMap shapes
#endif
vec4 shapes(vec2 p, float layer) {
    float s = abs(p.x) + abs(p.y);
    float a = (p.y < 0.0 ? 3.0 + p.x / s : 1.0 - p.x / s) * 1.5;   // 0 to 6 round the map
    float seed = floor(a * 0.5) * 7.0 + 1.0;
    float x = s * (mod(a, 2.0) < 1.0 ? 4.0 : -4.0);
    float tau = mod(iTime * 0.02, 2.0 * PER);
    return vec4(noise2(vec2(x / 350.0, tau), seed), noise2(vec2(x / 90.0, tau * 2.0), seed + 1.0),
                noise2(vec2(x / 25.0, tau * 4.0), seed + 6.0), 0.5) * 8.0 - 4.0;
}

// Stars, fixed to the sky. The sky is split into cube faces of N x N cells; 4% of the cells hold a
// star, kept away from the cell's edge. Each star is drawn about one pixel wide at any field of view.
vec3 stars(vec3 d, float pix) {
    vec3 a = abs(d);
    vec2 uv;
    float face;
    if (a.z >= a.x && a.z >= a.y) { uv = d.xy / a.z; face = d.z > 0.0 ? 1.0 : 2.0; }
    else if (a.x >= a.y)          { uv = d.yz / a.x; face = d.x > 0.0 ? 3.0 : 4.0; }
    else                          { uv = d.xz / a.y; face = d.y > 0.0 ? 5.0 : 6.0; }
    const float N = 300.0;
    vec2 g = uv * N;
    vec2 cell = floor(g);
    float h = hash3(vec3(cell, face));
    if (h > 0.04) return vec3(0.0);
    vec2 pos = 0.5 + (vec2(hash3(vec3(cell, face + 10.0)), hash3(vec3(cell, face + 20.0))) - 0.5) * 0.6;
    float ang = length(g - cell - pos) / N / max(a.x, max(a.y, a.z)) * 0.7854 * 1.27;
    float core = exp(-pow(ang / (pix * 0.55), 2.0));
    // Mostly faint, a few bright: magnitude-like spread.
    float mag = pow(1.0 - h / 0.04, 8.0) * 1.6 + 0.05;
    float tint = hash3(vec3(cell, face + 30.0));
    vec3 col = mix(vec3(0.75, 0.82, 1.0), vec3(1.0, 0.9, 0.75), tint);
    return col * core * mag;
}

void main() {
    vec3 d = normalize(vRay);
    float pix = max(length(fwidth(d)), 1e-4); // the view angle one pixel covers, before any branch
    float ep = max(d.z, 0.0);

    // Polar night: deep navy overhead, a dim teal band near the horizon (airglow and distant twilight).
    vec3 zenith = vec3(0.020, 0.045, 0.095);
    vec3 horizon = vec3(0.060, 0.140, 0.190);
    vec3 col = mix(horizon, zenith, pow(ep, 0.4));
    col += stars(d, pix) * smoothstep(0.0, 0.15, d.z);

    if (d.z > 0.004) {
        // Aurora time: the curtains drift and fold slowly. tau wraps at 2 PER; every pattern it moves
        // (at 0.5, 1, 2, 4 and 6 times tau) then moves by whole periods, so the loop (12800 s) has no jump.
        float tau = mod(iTime * 0.02, 2.0 * PER);
        float hl = length(d.xy);
        vec2 e = d.xy / max(hl, 1e-4);   // the view's direction across the ground
        float slope = d.z / max(hl, 1e-4);
        float dh = (A_TOP - A_BOT) / float(STEPS);
        float ds = dh / max(d.z, 0.02);  // path length between neighbouring slices
        float sp = dh / slope;           // ground distance between neighbouring slices
        vec3 light = vec3(0.0);
        // Each curtain is a vertical sheet 3 km thick. The ray is sampled at STEPS+1 altitudes; between
        // two samples its offset from the sheet is taken as linear, and the sheet's Gaussian profile is
        // integrated over that segment exactly (erf). Height, rays and activity are read where the
        // segment comes closest to the sheet, not at the samples, so nothing steps from slice to slice
        // (debug: reading the rays at the samples drew them as hatching).
        vec3 prevD = vec3(0.0);           // each curtain's offset at the previous sample
        float prevX = 0.0;
        for (int i = 0; i <= STEPS; i++) {
            float alt = A_BOT + float(i) * dh;
            float r = alt / slope;            // ground distance where the ray is at this altitude
            if (r - sp > R_MAX) break;        // the whole segment is past the fade-out below
            vec2 q = e * r;                   // that point, km: x east, y north
            float lodA = r * pix;             // km one pixel covers out there
            // Three curtains running east-west: one passing nearly overhead, one to the north, one south.
            for (int k = 0; k < 3; k++) {
                float fk = float(k);
                float y0 = (k == 0) ? 40.0 : ((k == 1) ? 260.0 : -300.0);
                float bright = (k == 0) ? 1.0 : ((k == 1) ? 1.4 : 1.2);
                float seed = fk * 7.0 + 1.0;
                // The sheet's path across the ground: slow large bends and quicker folds, both evolving.
                // Small kinks (25 km) make the lower edge ragged. Each bend fades out where it is too
                // fine for the pixel or for the samples to follow (bends finer than the slice spacing
                // drew ribs; they were gone at 160 slices).
                float lodS = max(lodA, sp * 1.5);
                // Read down the middle of this half curtain's sector of the map.
                float a = (fk * 2.0 + (q.x < 0.0 ? 1.5 : 0.5)) / 1.5;
                vec2 dir = vec2(a < 2.0 ? 1.0 - a : a - 3.0, 0.0);
                dir.y = a < 2.0 ? 1.0 - abs(dir.x) : abs(dir.x) - 1.0;
                vec4 bend = shapeMap(dir * abs(q.x) * 0.25, 0.0) * 0.125;
                float yc = y0 + bend.x * 220.0
                              + bend.y * 70.0 * smoothstep(1.5, 3.0, 90.0 / lodS)
                              + bend.z * 18.0 * smoothstep(1.5, 3.0, 25.0 / lodS);
                float dist = (q.y - yc) / 3.0;  // offset in sheet thicknesses
                float pd = (k == 0) ? prevD.x : ((k == 1) ? prevD.y : prevD.z);
                if (k == 0) prevD.x = dist; else if (k == 1) prevD.y = dist; else prevD.z = dist;
                if (i == 0) continue;
                // Path length inside the sheet along this segment, km. (Not capped: a cap where it is
                // seen edge-on drew ribs; at most it is the segment's length, and the roll-off below
                // keeps the brightest folds from clipping.)
                float dd = dist - pd;
                float de = erfA(dist) - erfA(pd);
                float seg = abs(dd) > 1e-3 ? de / dd : exp(-dist * dist) * 1.1284;
                seg *= 0.8862 * ds;
                if (seg < 0.002) continue;
                // Read the sheet at the segment's light-weighted centre (the crossing, if it crosses).
                float f = 0.5;
                if (abs(dd) > 1e-3 && abs(de) > 1e-5)
                    f = clamp(((exp(-pd * pd) - exp(-dist * dist)) / (1.7725 * de) - pd) / dd, 0.0, 1.0);
                float x = mix(prevX, q.x, f);
                // How far along the sheet this segment runs inside it: seen edge-on that is many km, and
                // ray detail finer than it is averaged out (it would otherwise ribbon from slice to slice).
                // The same goes for height: the segment then spans its whole slice in height, and the
                // sharp lower edge and pink fringe are averaged over that span (read at one height
                // they drew the edge's contour lines as ribs, with the rays off too).
                float inside = min(1.0, 2.0 / max(abs(dd), 1e-3));
                float spanX = abs(q.x - prevX) * inside;
                float spanH = dh * inside;
                float lodR = max(lodA, spanX);
                float altC = alt - (1.0 - f) * dh;
                // Where along it the curtain is active: it breaks into lit stretches.
                float act = smoothstep(0.22, 0.7, noise2(vec2(x / 700.0, tau * 0.5), seed + 2.0));
                // Height above this stretch's lower edge (100-110 km): sharp bottom, slow fade upward.
                float h = altC - A_BOT - noise2(vec2(x / 200.0, tau), seed + 3.0) * 10.0;
                if (h < -0.5 * spanH) continue;
                float green = smoothstep(-0.5 * spanH, 3.0 + 0.5 * spanH, h) * exp(-max(h, 0.0) / 38.0);
                float red = smoothstep(25.0, 90.0, h) * exp(-max(h - 90.0, 0.0) / 50.0) * 0.18;
                float pw = 4.0 + spanH * spanH;
                float pink = exp(-h * h / pw) * 0.5 / sqrt(pw);
                // Rays: brightness varying along the sheet but not with height, drifting along it. Each
                // layer fades out where it is too fine for the pixel. (Drift wraps by 2 and 6 periods.)
                float r1 = noise2(vec2(x / 6.0 + tau * 2.0, 3.0), seed + 4.0);
                float r2 = noise2(vec2(x / 1.8 - tau * 6.0, 5.0), seed + 5.0);
                float w1 = smoothstep(1.5, 3.0, 6.0 / lodR);
                float w2 = smoothstep(1.5, 3.0, 1.8 / lodR);
                float rays = 0.45 + mix(0.3, r1 * r1 * 1.4, w1) + mix(0.1, (r2 - 0.5) * 0.5, w2);
                // Far curtains fade out by distance (cutting at a sample instead drew one band per slice
                // near the horizon).
                float em = seg * act * bright * rays * 0.085
                         * (1.0 - smoothstep(R_MAX * 0.6, R_MAX, altC / slope));
                light += em * (vec3(0.12, 1.0, 0.42) * green + vec3(0.75, 0.12, 0.55) * red
                               + vec3(0.95, 0.35, 0.65) * pink * green);
            }
            prevX = q.x;
        }
        // Distant curtains near the horizon dim through more air.
        light *= exp(-0.012 / max(d.z, 0.01));
        // Soft roll-off: the brightest folds saturate instead of clipping.
        col += vec3(1.0) - exp(-light);
    }

    // At the horizon itself the sky is the fog's colour, fading to its own over 12 degrees (d.z 0.208): the far
    // ground stands fully fogged right under the horizon, so any difference there showed as a hard line (over
    // 6 the side away from a sunset still read as a band).
    float fog = max(exp(-ep * 14.0) * uHorizonBlend, (1.0 - smoothstep(0.0, 0.208, d.z)) * min(uHorizonBlend * 4.0, 1.0));
    col = mix(col, uHazeColor, clamp(fog, 0.0, 1.0));
    gl_FragColor = vec4(col, uAlpha);
}
