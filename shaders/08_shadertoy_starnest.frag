// 08_shadertoy_starnest.frag
// Written in native Shadertoy `mainImage` format (GLSL 330 compatibility wrapper).
// Inspired by Kali's "Star Nest" volumetric fractal starfield. A slow drift through dark
// space; the music only breathes brightness into it.
// MarmaladeSkies haze 23 19 24 live  (starts at the horizon's average colour, then follows the stars passing through)

const float TILE = 0.85;

mat2 rot2(float a) {
    float c = cos(a), s = sin(a);
    return mat2(c, -s, s, c);
}

vec3 aces(vec3 x) {
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
}

void mainImage(out vec4 fragColor, in vec2 fragCoord) {
    vec3 dir = normalize(vRay);

    // Horizon fog: exactly the haze colour at the horizon, where the far ground stands fully fogged, fading into the
    // sky's own colour over 12 degrees (dir.z 0.208). All of it is haze below, so nothing else is drawn there.
    float fog = max(exp(-max(dir.z, 0.0) * 6.5) * uHorizonBlend, (1.0 - smoothstep(0.0, 0.208, dir.z)) * min(uHorizonBlend * 4.0, 1.0));
    if (fog >= 1.0) {
        fragColor = vec4(uHazeColor, 1.0);
        return;
    }

    dir.xy = rot2(iTime * 0.004) * dir.xy;

    vec3 from = vec3(1.0, 0.5, 0.5) + vec3(0.010, 0.006, 0.014) * (iTime + uBassTime * 0.5);

    float s = 0.1;
    float fade = 1.0;
    vec3 v = vec3(0.0);

    for (int r = 0; r < 16; r++) {
        vec3 p = from + s * dir * 0.5;
        p = abs(vec3(TILE) - mod(p, vec3(TILE * 2.0))); // tiling fold

        // Folds p = abs(p) / dot(p, p) - 0.53 and adds up how much its length changes. One inverse root r gives
        // both: the length is r times the square, the next division is by r twice.
        float pa = 0.0;
        float a = 0.0;
        float r2 = 1.0 / max(dot(p, p), 1e-5);
        for (int i = 0; i < 15; i++) {
            p = abs(p) * r2 - 0.53;
            float l2 = max(dot(p, p), 1e-5);
            float ir = inversesqrt(l2);
            float len = l2 * ir;
            a += abs(len - pa);
            pa = len;
            r2 = ir * ir;
        }

        float dm = max(0.0, 0.3 - a * a * 0.001); // dark matter
        a *= a * a;
        if (r > 6) fade *= 1.0 - dm;

        v += fade * 0.6;
        v += vec3(s, s * s, s * s * s * s) * a * 0.0015 * fade;
        fade *= 0.73;
        s += 0.1;
    }

    float lum = length(v);
    vec3 col = mix(vec3(lum), v, 0.85) * 0.01;
    // Squaring keeps the space between the stars dark; the linear part is a faint nebula.
    col = (col * 0.65 + col * col * 1.5) * vec3(0.72, 0.9, 1.35);
    col = mix(aces(col * (1.0 + 0.35 * uEnergy + 0.3 * uBeat)), uHazeColor, fog);

    fragColor = vec4(col, 1.0);
}
