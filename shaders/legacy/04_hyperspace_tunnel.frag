#version 120
// 3D Spherical Psychedelic Plasma & Electric Nebula Dome (seamless 360-degree domain warp).
// MarmaladeSkies haze 61 57 75 live  (starts at the horizon's average colour, then follows it through every hue)

uniform float iTime;
uniform sampler2D iChannel0;
uniform float uBass, uMid, uTreble, uEnergy, uBeat, uAlpha;
uniform vec3 uHazeColor;
uniform float uHorizonBlend;

varying vec3 vRay;

// Smooth 3D trigonometric domain-warped turbulence (fast, completely seamless on a sphere!)
float gyroid(vec3 p) {
    return dot(sin(p), cos(p.yzx));
}

float fbm3d(vec3 p, float t) {
    float sum = 0.0;
    float amp = 0.52;
    for (int i = 0; i < 4; i++) {
        p += vec3(sin(t * 0.4 + p.y), cos(t * 0.35 + p.z), sin(t * 0.3 + p.x)) * 0.35;
        sum += amp * gyroid(p);
        p = p * 1.92 + vec3(1.3, 2.7, 0.9);
        amp *= 0.5;
    }
    return sum;
}

vec3 palette(float t) {
    vec3 a = vec3(0.45, 0.40, 0.55);
    vec3 b = vec3(0.50, 0.45, 0.45);
    vec3 c = vec3(1.0, 1.0, 1.0);
    vec3 d = vec3(0.00, 0.33, 0.67);
    return a + b * cos(6.2831853 * (c * t + d));
}

void main() {
    vec3 d = normalize(vRay);
    float t = iTime * 0.45 + uBass * 0.35;

    // Slowly rotate the celestial sphere around Z
    float ang = iTime * 0.08;
    float cs = cos(ang), sn = sin(ang);
    vec3 rd = vec3(d.x * cs - d.y * sn, d.x * sn + d.y * cs, d.z);

    // Sample spectrum by elevation & symmetric azimuth (seamless)
    float az = clamp(abs(atan(rd.y, rd.x)) / 3.14159265, 0.0, 1.0);
    float spec = texture2D(iChannel0, vec2(abs(rd.z) * 0.7, 0.25)).r;
    float wave = (texture2D(iChannel0, vec2(az, 0.75)).r - 0.5) * 2.0;

    // Two-stage 3D domain warp for liquid psychedelic clouds
    vec3 p = rd * (2.6 + uBass * 0.55);
    float n1 = fbm3d(p, t);
    float n2 = fbm3d(p + vec3(n1 * 0.85, -n1 * 0.65, n1 * 0.5), t * 1.25);

    // Electric ridge filaments driven by mid/treble
    float ridges = exp(-abs(n2) * (5.5 - uTreble * 2.0));
    float filaments = exp(-abs(n1 + wave * 0.25) * 9.0) * (0.4 + uMid * 1.1);

    vec3 col1 = palette(n1 * 0.32 + iTime * 0.04 + uBass * 0.15);
    vec3 col2 = palette(n2 * 0.45 - iTime * 0.06 + 0.35);

    vec3 col = mix(col1 * 0.25, col2 * 0.85, smoothstep(-0.8, 0.9, n2));
    col += col2 * ridges * (0.55 + spec * 0.95 + uBeat * 0.75);
    col += vec3(0.6, 0.95, 1.0) * filaments * (0.45 + uTreble * 0.9);

    // Subtle horizon atmosphere tint so it blends nicely into Tribes terrain fog
    col *= 0.75 + 0.35 * smoothstep(-0.3, 0.5, d.z);
    col = col / (1.0 + col * 0.35);

    // Horizon fog: exactly the haze colour at the horizon, where the far ground stands fully fogged,
    // fading into the sky's own colour over 12 degrees (d.z 0.208).
    col = mix(col, uHazeColor, (1.0 - smoothstep(0.0, 0.208, d.z)) * min(uHorizonBlend * 4.0, 1.0));

    gl_FragColor = vec4(col, uAlpha);
}
