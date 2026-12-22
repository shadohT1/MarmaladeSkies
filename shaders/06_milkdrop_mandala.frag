#version 120
// 06_milkdrop_mandala.frag
// 1024x1024 HDR MilkDrop-style 8-fold Sacred Geometry & Liquid Glass Mandala.
// Frame-rate independent feedback (identical brightness at 60 FPS and 300+ FPS).
// MarmaladeSkies haze 30 21 31 live  (the horizon glow's average, which the fog then follows through its colours)

uniform float iTime;
uniform float iTimeDelta;
uniform vec2 iResolution;
uniform sampler2D iChannel0;
uniform sampler2D uPrevFrame;
uniform float uBass, uMid, uTreble, uEnergy, uBeat;
uniform float uBassTime, uMidTime, uTrebleTime, uBeatTime;
uniform int uProjection;

varying vec2 vUv;

mat2 rot2(float a) {
    float c = cos(a), s = sin(a);
    return mat2(c, -s, s, c);
}

vec3 palette(float t) {
    vec3 a = vec3(0.45, 0.38, 0.52);
    vec3 b = vec3(0.52, 0.46, 0.48);
    vec3 c = vec3(1.0, 1.0, 1.0);
    vec3 d = vec3(0.10, 0.42, 0.78);
    return a + b * cos(6.2831853 * (c * t + d));
}

void main() {
    float dt = clamp(iTimeDelta, 0.0002, 0.05);
    float step60 = dt * 60.0;
    vec2 p = vUv - 0.5;
    float r = length(p);
    float a = atan(p.y, p.x);

    // 1. Liquid glass radial refraction warp
    float breath = 0.012 + 0.016 * uBass + 0.022 * uBeat;
    float zoom = 1.0 - breath * step60;
    float spin = (0.0055 * cos(uMidTime * 0.24) + 0.010 * (uTreble - uBass)) * step60;

    float ripple = sin(a * 8.0 - uMidTime * 1.4) * (0.0016 + uMid * 0.0024) * step60;
    vec2 wp = rot2(spin) * (p * zoom) + normalize(p + vec2(1e-4)) * ripple;

    // Chromatic prismatic HDR feedback trail
    vec2 prevUv = wp + 0.5;
    vec2 tangent = vec2(-p.y, p.x) / max(r, 0.001);
    vec2 disp = tangent * (0.0010 + uBeat * 0.0024) * step60;
    vec3 prev;
    prev.r = texture2D(uPrevFrame, prevUv + disp).r;
    prev.g = texture2D(uPrevFrame, prevUv).g;
    prev.b = texture2D(uPrevFrame, prevUv - disp).b;

    vec3 col = prev * pow(0.925, step60);

    // 2. 8-fold mirrored sacred geometry domain
    float sec = 3.14159265 / 4.0;
    float ka = abs(mod(a + 3.14159265 + uMidTime * 0.10, sec) - sec * 0.5);
    vec2 kp = vec2(cos(ka), sin(ka)) * r;

    float freqU = clamp(r * 1.45, 0.01, 0.85);
    float spec = texture2D(iChannel0, vec2(freqU, 0.25)).r;
    float wave = (texture2D(iChannel0, vec2(clamp(ka / (sec * 0.5), 0.01, 0.99), 0.75)).r - 0.5) * 2.0;

    // Interlocking Flower-of-Life circles (crisp thin lines with dark spacing between petals)
    float petals = 0.0;
    for (int i = 0; i < 3; i++) {
        float fi = float(i);
        float cDist = 0.11 + fi * 0.095 + 0.028 * sin(uBassTime * (0.55 + fi * 0.22));
        vec2 center = vec2(cDist, 0.0);
        float rad = 0.068 + 0.028 * fi + spec * 0.036 + uBeat * 0.018;
        float dCirc = abs(length(kp - center) - rad);
        petals += exp(-dCirc * 190.0) + 0.00035 / (dCirc + 0.0016);
    }

    vec2 sp = rot2(uMidTime * 0.14) * kp;
    float dStar = abs(abs(sp.x) * 0.7071 + abs(sp.y) * 0.7071 - (0.20 + uBass * 0.05 + wave * 0.02));
    float starGlow = exp(-dStar * 170.0) + 0.0005 / (dStar + 0.0018);

    float dSpoke = abs(kp.y - wave * 0.022 * r * 3.0);
    float spokeGlow = exp(-dSpoke * 210.0) * (1.0 - smoothstep(0.05, 0.45, r)) * (0.20 + uTreble * 1.1);

    vec3 cA = palette(uMidTime * 0.04 + r * 1.35);
    vec3 cB = palette(uMidTime * 0.04 + 0.45 - r * 0.95);

    // Scale emitted light by step60 so steady-state brightness is identical at any FPS
    vec3 emit = vec3(0.0);
    emit += cA * petals * (0.045 + uEnergy * 0.065 + uBeat * 0.055);
    emit += mix(cB, vec3(1.0), 0.25) * starGlow * (0.060 + uBass * 0.095 + uBeat * 0.11);
    emit += cB * spokeGlow * 0.09;

    float heart = exp(-r * 24.0) * (0.05 + uBeat * 0.18);
    emit += mix(cA, vec3(1.0), 0.45) * heart;

    // Soft glow in the petals' colour over the last 12 degrees above the dome's horizon (r 0.49), black otherwise
    float rim = smoothstep(0.397, 0.49, r) * (1.0 - smoothstep(0.49, 0.58, r));
    if (uProjection == 0) emit += palette(uMidTime * 0.04 + 0.66) * rim * 0.018;

    col += emit * step60;
    col = clamp(col, 0.0, 3.0);

    gl_FragColor = vec4(col, 1.0);
}
