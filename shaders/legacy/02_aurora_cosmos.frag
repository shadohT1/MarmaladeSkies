#version 120
// True 360-degree 3D audio-reactive Aurora Borealis + starfield sky.
// MarmaladeSkies haze 12 15 38 (the horizon's average colour: the world's fog fades into it, not the map's)

uniform float iTime;
uniform sampler2D iChannel0;
uniform float uBass, uMid, uTreble, uEnergy, uBeat, uAlpha;
uniform vec3 uHazeColor;
uniform float uHorizonBlend;

varying vec3 vRay;

float hash21(vec2 p) {
    p = fract(p * vec2(234.34, 435.345));
    p += dot(p, p + 34.23);
    return fract(p.x * p.y);
}

float noise(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = hash21(i);
    float b = hash21(i + vec2(1.0, 0.0));
    float c = hash21(i + vec2(0.0, 1.0));
    float d = hash21(i + vec2(1.0, 1.0));
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}

float fbm(vec2 p) {
    float v = 0.0;
    float amp = 0.5;
    for (int i = 0; i < 4; i++) {
        v += amp * noise(p);
        p = mat2(0.8, 0.6, -0.6, 0.8) * p * 2.02 + vec2(1.7, 9.2);
        amp *= 0.5;
    }
    return v;
}

void main() {
    vec3 d = normalize(vRay);
    float az = atan(d.y, d.x);            // -pi..pi around horizon
    float el = asin(clamp(d.z, -1.0, 1.0)); // -pi/2..pi/2 elevation

    // Deep night gradient
    float h = clamp(d.z * 0.5 + 0.5, 0.0, 1.0);
    vec3 col = mix(vec3(0.01, 0.02, 0.05), vec3(0.03, 0.015, 0.09), h);
    col += vec3(0.02, 0.04, 0.09) * exp(-abs(d.z) * 5.0) * (0.6 + uBass * 0.8);

    // Subtle crisp starfield on the upper hemisphere
    if (d.z > -0.15) {
        vec2 skyPlane = d.xy / (abs(d.z) + 0.35);
        vec2 starCell = floor(skyPlane * 65.0);
        vec2 starLocal = fract(skyPlane * 65.0) - 0.5;
        float rnd = hash21(starCell);
        if (rnd > 0.965) {
            float twinkle = 0.65 + 0.35 * sin(iTime * (2.0 + rnd * 6.0) + rnd * 40.0);
            float star = exp(-dot(starLocal, starLocal) * 60.0) * twinkle * (0.7 + uTreble * 0.9);
            col += mix(vec3(0.75, 0.85, 1.0), vec3(1.0, 0.85, 0.7), fract(rnd * 17.3)) * star;
        }
    }

    // Multi-layered audio-reactive aurora curtains wrapping 360 degrees seamlessly
    float symU = clamp(abs(az) / 3.14159265, 0.0, 1.0);
    float spec = texture2D(iChannel0, vec2(symU * 0.65, 0.25)).r;
    float wave = (texture2D(iChannel0, vec2(symU, 0.75)).r - 0.5) * 2.0;

    float above = smoothstep(-0.12, 0.08, d.z);
    if (above > 0.001) {
        vec2 p = d.xy / (max(d.z, 0.08) + 0.22);
        vec3 auroraSum = vec3(0.0);
        for (int i = 0; i < 3; i++) {
            float fi = float(i);
            float t = iTime * (0.18 + fi * 0.06);
            float n = fbm(p * (1.2 + fi * 0.5) + vec2(t, -t * 0.7));
            float curtain = sin(az * (3.0 + fi * 2.0) + n * 4.5 + iTime * 0.4 + uBass * 1.8);
            float bandEl = 0.28 + fi * 0.22 + 0.14 * curtain + spec * 0.18 + wave * 0.04;
            float vertical = exp(-abs(el - bandEl) * (8.0 - fi * 1.4));
            // Vertical shimmer streaks
            float streak = 0.55 + 0.45 * sin(az * 24.0 + n * 10.0 + iTime * 1.5);
            vec3 cA = mix(vec3(0.05, 0.95, 0.65), vec3(0.15, 0.45, 1.0), fi * 0.5);
            vec3 cB = mix(vec3(0.85, 0.15, 0.85), vec3(1.0, 0.35, 0.55), clamp(uMid + uBeat * 0.5, 0.0, 1.0));
            vec3 ribbonCol = mix(cA, cB, smoothstep(0.15, 0.85, n + uTreble * 0.3));
            auroraSum += ribbonCol * vertical * streak * (0.45 + spec * 0.85 + uBass * 0.45 + uBeat * 0.35);
        }
        col += auroraSum * above * 0.75;
    }

    // Horizon fog: exactly the haze colour at the horizon, where the far ground stands fully fogged,
    // fading into the sky's own colour over 12 degrees (d.z 0.208).
    col = mix(col, uHazeColor, (1.0 - smoothstep(0.0, 0.208, d.z)) * min(uHorizonBlend * 4.0, 1.0));

    gl_FragColor = vec4(col, uAlpha);
}
