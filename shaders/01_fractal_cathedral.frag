#version 120
// 01_fractal_cathedral.frag (v0.3)
// Smooth 3D raymarched kaleidoscopic fractal cathedral (KIFS) with monotonic audio clocks,
// atmospheric depth falloff, and natural horizon fog harmony.
// MarmaladeSkies haze 44 39 69 live  (starts at the horizon's average colour, then follows it through every hue)

uniform float iTime;
uniform sampler2D iChannel0;
uniform float uBass, uMid, uTreble, uEnergy, uBeat, uAlpha;
uniform float uBassTime, uMidTime, uTrebleTime, uBeatTime;
uniform vec3 uHazeColor;
uniform float uHorizonBlend;

varying vec3 vRay;

mat2 rot2(float a) {
    float c = cos(a), s = sin(a);
    return mat2(c, -s, s, c);
}

// a + b * cos(2 pi (t + d)) with d = (0.06, 0.36, 0.74), from one sine and one cosine.
vec3 palette(float t) {
    vec3 a = vec3(0.42, 0.36, 0.54);
    vec3 b = vec3(0.50, 0.44, 0.48);
    const vec3 d = 6.2831853 * vec3(0.06, 0.36, 0.74);
    t *= 6.2831853;
    return a + (b * cos(d)) * cos(t) - (b * sin(d)) * sin(t);
}

vec3 aces(vec3 x) {
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
}

// Six folds, each a mirror, a turn by r1 in xy and by r2 in yz, and a scaling by 1.48 about `centre`.
// r1's x row and r2 already hold the 1.48. The trap is kept squared, so there is one root instead of 18.
vec2 mapFractal(vec3 p, mat2 r1, mat2 r2, vec3 centre) {
    p = mod(p + 2.2, 4.4) - 2.2;

    float shrink = 1.0;
    float trap = 1e10;

    for (int i = 0; i < 6; i++) {
        // Largest part first, smallest last
        p = abs(p);
        vec2 a = vec2(max(p.x, p.y), min(p.x, p.y));
        float m = min(a.x, p.z);
        p = vec3(max(a.x, p.z), max(a.y, m), min(a.y, m));

        vec2 q = p.x * r1[0] + (p.y * r1[1] - vec2(centre.x, 0.0));
        p = vec3(q.x, q.y * r2[0] + (p.z * r2[1] - centre.yz));
        shrink *= 1.0 / (1.48 * 1.48);

        // Distance to the nearest axis
        vec3 s = p * p;
        trap = min(trap, min(s.x + min(s.y, s.z), s.y + s.z) * shrink);
    }

    // Rounded smooth struts reduce aliasing/shimmering during fast skiing
    const float scale = 1.48 * 1.48 * 1.48 * 1.48 * 1.48 * 1.48;
    float dBox = length(max(abs(p) - vec3(0.50, 0.10, 0.10), 0.0)) - 0.05;
    float dCyl = length(p.yz) - 0.085;
    return vec2(min(dBox, dCyl) / scale, sqrt(trap));
}

void main() {
    vec3 rd = normalize(vRay);

    // Horizon fog: exactly the haze colour at the horizon, where the far ground stands fully fogged,
    // fading into the sky's own colour over 12 degrees. All of it is haze below, so nothing else is drawn there.
    float el = degrees(asin(clamp(rd.z, -1.0, 1.0)));
    float fog = max(exp(-max(rd.z, 0.0) * 6.5) * uHorizonBlend, (1.0 - smoothstep(0.0, 12.0, el)) * min(uHorizonBlend * 4.0, 1.0));
    if (fog >= 1.0) {
        gl_FragColor = vec4(uHazeColor, uAlpha);
        return;
    }

    // Monotonic smooth travel along Z driven by uBassTime
    vec3 ro = vec3(
        sin(uMidTime * 0.14) * 1.4,
        cos(uMidTime * 0.11) * 1.4,
        uBassTime * 0.55
    );

    vec3 dir = rd;
    dir.xy = rot2(iTime * 0.03) * dir.xy;

    // Monotonic audio-integrated fold angles: always glide forward, never jerk backward
    mat2 r1 = rot2(0.54 + 0.22 * sin(uMidTime * 0.28));
    mat2 r2 = rot2(0.38 + 0.18 * cos(uBassTime * 0.22)) * 1.48;
    r1[0].x *= 1.48;
    r1[1].x *= 1.48;
    vec3 centre = vec3(1.02, 0.58, 0.36 + 0.08 * sin(uMidTime * 0.35));

    float dist = 0.45;
    vec3 accum = vec3(0.0);

    for (int i = 0; i < 40; i++) {
        vec3 p = ro + dir * dist;
        vec2 res = mapFractal(p, r1, r2, centre);
        float d = max(abs(res.x), 0.022);

        float freqU = clamp(fract(dist * 0.08 + res.y * 1.4) * 0.72, 0.01, 0.85);
        float spec = texture2D(iChannel0, vec2(freqU, 0.25)).r;

        float fade = exp(-dist * 0.24) * smoothstep(0.45, 1.35, dist);
        float glow = (0.011 / (d * d + 0.012)) * fade;
        float core = exp(-d * 24.0) * fade;

        vec3 col = palette(res.y * 1.6 + dist * 0.065 - uMidTime * 0.05);
        vec3 spark = mix(col, vec3(1.0, 0.95, 0.88), clamp(core * 0.6 + uBeat * 0.35, 0.0, 1.0));
        accum += spark * glow * (0.020 + spec * 0.055 + uBass * 0.028 + uBeat * 0.042);

        float arc = exp(-res.y * 24.0) * fade * (0.12 + uTreble * 1.05 + uBeat * 0.65);
        accum += vec3(0.35, 0.85, 1.0) * arc * 0.026;

        dist += d * 0.62 + 0.028;
        if (dist > 14.5) break;
    }

    vec3 bg = mix(vec3(0.012, 0.015, 0.038), vec3(0.028, 0.012, 0.058), clamp(rd.z * 0.5 + 0.5, 0.0, 1.0));
    vec3 finalCol = aces(bg + accum * (0.85 + uEnergy * 0.4));
    finalCol = mix(finalCol, uHazeColor, fog);

    gl_FragColor = vec4(finalCol, uAlpha);
}
