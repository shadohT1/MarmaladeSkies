#version 120
// MilkDrop-style 6-fold Kaleidoscope Feedback with beat-reactive geometry and wave ribbons.
// Uses uPrevFrame (ping-pong FBO) -> projects onto 3D sky dome / cube / screen.
// MarmaladeSkies haze 31 31 32 live  (the horizon glow's average, which the fog then follows through its colours)

uniform float iTime;
uniform float iTimeDelta;
uniform vec2 iResolution;
uniform sampler2D iChannel0;
uniform sampler2D uPrevFrame;
uniform float uBass, uMid, uTreble, uEnergy, uBeat;
uniform int uProjection;

varying vec2 vUv;

vec3 hsv2rgb(vec3 c) {
    vec4 K = vec4(1.0, 2.0 / 3.0, 1.0 / 3.0, 3.0);
    vec3 p = abs(fract(c.xxx + K.xyz) * 6.0 - K.www);
    return c.z * mix(K.xxx, clamp(p - K.xxx, 0.0, 1.0), c.y);
}

void main() {
    float dt = clamp(iTimeDelta, 0.0002, 0.05);
    vec2 p = vUv - 0.5;
    float r = length(p);
    float a = atan(p.y, p.x);

    // Outward push + counter-swirl + mirror fold warp
    float stepScale = dt * 60.0;
    float push = 1.0 - (0.012 + uBass * 0.025 + uBeat * 0.03) * stepScale;
    float twist = (0.012 * cos(iTime * 0.45) + 0.015 * (uTreble - uBass)) * stepScale;
    float cs = cos(twist), sn = sin(twist);
    vec2 wp = mat2(cs, -sn, sn, cs) * (p * push);

    // Ripple distortion
    float ripple = sin(r * 22.0 - iTime * 3.5) * (0.0025 + uMid * 0.004) * stepScale;
    wp += normalize(p + vec2(1e-4)) * ripple;

    vec3 prev = texture2D(uPrevFrame, wp + 0.5).rgb;
    vec3 col = prev * pow(0.942, stepScale);

    // 6-fold kaleidoscope angular fold
    float sector = 3.14159265 / 3.0;
    float ka = mod(a + 3.14159265 + iTime * 0.2, sector);
    ka = abs(ka - sector * 0.5);
    vec2 kp = vec2(cos(ka), sin(ka)) * r;

    float freqU = clamp(r * 1.4, 0.01, 0.95);
    float spec = texture2D(iChannel0, vec2(freqU, 0.25)).r;
    float wave = (texture2D(iChannel0, vec2(clamp(ka / (sector * 0.5), 0.0, 1.0), 0.75)).r - 0.5) * 2.0;

    // Neon geometric petals + oscilloscope filaments
    float petal = abs(kp.y - 0.04 * sin(kp.x * 26.0 - iTime * 3.0) - wave * 0.05);
    float line1 = exp(-petal * 110.0) * (1.0 - smoothstep(0.05, 0.46, r)) * (0.5 + spec * 1.4 + uBeat * 0.8);

    float hexR = 0.22 + 0.06 * uBass + 0.05 * uBeat;
    float hexDist = abs(max(abs(kp.x) * 0.866 + kp.y * 0.5, kp.y) - hexR);
    float line2 = exp(-hexDist * 100.0) * (0.4 + uMid * 1.2 + uBeat * 0.9);

    vec3 c1 = hsv2rgb(vec3(fract(iTime * 0.06 + r * 0.7), 0.9, 1.0));
    vec3 c2 = hsv2rgb(vec3(fract(iTime * 0.06 + 0.45 + uTreble * 0.2), 0.85, 1.0));

    col += (c1 * line1 * 0.34 + c2 * line2 * 0.30) * stepScale;
    // Soft glow in the petals' colour over the last 12 degrees above the dome's horizon (r 0.49), black otherwise
    float rim = smoothstep(0.397, 0.49, r) * (1.0 - smoothstep(0.49, 0.58, r));
    if (uProjection == 0) col += hsv2rgb(vec3(fract(iTime * 0.06 + 0.34), 0.70, 1.0)) * rim * 0.016 * stepScale;
    col = min(col, vec3(3.0));
    gl_FragColor = vec4(col, 1.0);
}
