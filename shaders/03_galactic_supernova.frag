#version 120
// 03_galactic_supernova.frag (v0.3)
// 360-degree deep-space volumetric spiral galaxy, gravitational accretion halo,
// relativistic polar jets, 3-layer starfield, monotonic audio clocks & horizon fog harmony.
// MarmaladeSkies haze 47 24 81 (the horizon glow's average round the sky: the world's fog fades into it, not the map's)

uniform float iTime;
uniform sampler2D iChannel0;
uniform float uBass, uMid, uTreble, uEnergy, uBeat, uAlpha;
uniform float uBassTime, uMidTime, uTrebleTime, uBeatTime;
uniform vec3 uHazeColor;
uniform float uHorizonBlend;

varying vec3 vRay;

float hash31(vec3 p) {
    p = fract(p * vec3(443.8975, 397.2973, 491.1871));
    p += dot(p, p.yxz + 19.19);
    return fract((p.x + p.y) * p.z);
}

float vnoise3(vec3 p) {
    vec3 i = floor(p);
    vec3 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float n000 = hash31(i + vec3(0.0, 0.0, 0.0));
    float n100 = hash31(i + vec3(1.0, 0.0, 0.0));
    float n010 = hash31(i + vec3(0.0, 1.0, 0.0));
    float n110 = hash31(i + vec3(1.0, 1.0, 0.0));
    float n001 = hash31(i + vec3(0.0, 0.0, 1.0));
    float n101 = hash31(i + vec3(1.0, 0.0, 1.0));
    float n011 = hash31(i + vec3(0.0, 1.0, 1.0));
    float n111 = hash31(i + vec3(1.0, 1.0, 1.0));
    float nx00 = mix(n000, n100, f.x);
    float nx10 = mix(n010, n110, f.x);
    float nx01 = mix(n001, n101, f.x);
    float nx11 = mix(n011, n111, f.x);
    return mix(mix(nx00, nx10, f.y), mix(nx01, nx11, f.y), f.z);
}

float fbm3(vec3 p) {
    float v = 0.0;
    float a = 0.5;
    for (int i = 0; i < 4; i++) {
        v += a * vnoise3(p);
        p = p * 2.03 + vec3(3.1, 1.7, 2.3);
        a *= 0.5;
    }
    return v;
}

mat2 rot2(float a) {
    float c = cos(a), s = sin(a);
    return mat2(c, -s, s, c);
}

vec3 aces(vec3 x) {
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
}

vec3 starLayer(vec3 d, float scale, float density, float t, float sparkle) {
    vec3 p = d * scale;
    vec3 id = floor(p);
    vec3 f = fract(p) - 0.5;
    float rnd = hash31(id);
    if (rnd < density) return vec3(0.0);
    vec3 jitter = vec3(hash31(id + 7.1), hash31(id + 13.7), hash31(id + 29.3)) - 0.5;
    float dist = length(f - jitter * 0.55);
    float twinkle = 0.65 + 0.35 * sin(t * (2.2 + rnd * 6.0) + rnd * 60.0);
    float bright = (0.0022 / (dist * dist + 0.0012)) * twinkle * (0.7 + sparkle * 1.1);
    vec3 tint = mix(vec3(0.65, 0.82, 1.0), vec3(1.0, 0.80, 0.58), fract(rnd * 37.2));
    return tint * bright * (1.0 - smoothstep(0.05, 0.45, dist));
}

void main() {
    vec3 d = normalize(vRay);

    // Horizon fog: exactly the haze colour at the horizon, where the far ground stands fully fogged, fading into the
    // sky's own colour over 12 degrees (d.z 0.208). All of it is haze below, so nothing else is drawn there.
    float low = 1.0 - smoothstep(0.0, 0.208, d.z);
    float fog = max(exp(-max(d.z, 0.0) * 6.5) * uHorizonBlend, low * min(uHorizonBlend * 4.0, 1.0));
    if (fog >= 1.0) {
        gl_FragColor = vec4(uHazeColor, uAlpha);
        return;
    }

    vec3 g = d;
    g.yz = rot2(0.56) * g.yz;
    g.xy = rot2(iTime * 0.02) * g.xy;

    vec3 col = vec3(0.006, 0.008, 0.018);

    // 1. 3-layer seamless 3D starfield
    col += starLayer(g, 38.0, 0.945, uTrebleTime, uTreble) * 0.45;
    col += starLayer(g, 72.0, 0.955, uTrebleTime * 1.25, uTreble) * 0.32;
    col += starLayer(g, 120.0, 0.968, uMidTime * 1.4, uMid) * 0.22;

    // 2. Milky Way volumetric cosmic dust nebulae
    float galPlane = exp(-abs(g.z) * 4.8);
    float n1 = fbm3(g * 3.2 + vec3(uMidTime * 0.025, -uMidTime * 0.018, 0.0));
    float n2 = fbm3(g * 6.5 - vec3(0.0, uBassTime * 0.03, uMidTime * 0.015) + n1 * 1.2);
    float dustLane = smoothstep(0.32, 0.68, n2) * exp(-abs(g.z) * 14.0);

    vec3 nebA = vec3(0.12, 0.32, 0.85);
    vec3 nebB = vec3(0.88, 0.18, 0.58);
    vec3 nebC = vec3(1.0, 0.58, 0.22);
    vec3 nebCol = mix(nebA, nebB, smoothstep(0.25, 0.75, n1));
    nebCol = mix(nebCol, nebC, smoothstep(0.55, 0.85, n2));

    float galSpec = texture2D(iChannel0, vec2(clamp(abs(g.x) * 0.7, 0.01, 0.85), 0.25)).r;
    col += nebCol * galPlane * pow(n1, 1.5) * (0.65 + uBass * 0.85 + galSpec * 0.75);
    col *= (1.0 - dustLane * 0.65);

    // 3. Supernova / Black Hole Accretion Vortex anchored high in the sky
    vec3 coreDir = normalize(vec3(0.28, 0.42, 0.86));
    vec3 tX = normalize(cross(vec3(0.0, 1.0, 0.0), coreDir));
    vec3 tY = cross(coreDir, tX);

    float cosC = dot(d, coreDir);
    if (cosC > 0.1) {
        vec2 local = vec2(dot(d, tX), dot(d, tY)) / max(cosC, 0.25);
        vec2 disk = rot2(-0.35) * local;
        disk.y *= 1.55;
        float r = length(disk);
        float ang = atan(disk.y, disk.x);

        // Smooth monotonic swirl driven by uBassTime
        float swirl = ang + 5.2 * log(r + 0.06) - uBassTime * 0.55;
        float arms = pow(0.5 + 0.5 * cos(swirl * 3.0), 2.5);
        float fine = pow(0.5 + 0.5 * sin(swirl * 6.0 + n2 * 4.0), 3.0);

        float radialFreq = clamp(r * 1.15, 0.02, 0.82);
        float spec = texture2D(iChannel0, vec2(radialFreq, 0.25)).r;

        float diskEnvelope = exp(-r * 3.4) * smoothstep(0.035, 0.11, r);
        vec3 diskCol = mix(vec3(1.0, 0.72, 0.32), vec3(0.25, 0.65, 1.0), clamp(r * 1.8, 0.0, 1.0));
        diskCol = mix(diskCol, vec3(0.95, 0.25, 0.85), clamp(uMid * 0.65, 0.0, 1.0));

        col += diskCol * diskEnvelope * (0.35 + arms * 1.15 + fine * 0.65) * (0.65 + spec * 1.35 + uBeat * 0.75);

        float eventHorizon = smoothstep(0.048, 0.068, r);
        float photonRing = 0.0022 / (abs(r - (0.068 + uBeat * 0.010)) + 0.0025);
        col *= mix(0.08, 1.0, eventHorizon);
        col += vec3(1.0, 0.82, 0.52) * photonRing * (0.45 + uBass * 0.75 + uBeat * 1.1);

        vec2 jetP = rot2(-0.35) * local;
        float jetBeam = exp(-abs(jetP.x) * (42.0 - uBass * 10.0)) * exp(-abs(jetP.y) * 2.8) * smoothstep(0.05, 0.14, abs(jetP.y));
        col += vec3(0.35, 0.82, 1.0) * jetBeam * (0.35 + uBass * 0.9 + uBeat * 1.5);
    }

    // Soft glow in the nebula's violet over the last 12 degrees above the horizon, black otherwise.
    col += vec3(0.10, 0.06, 0.16) * low;

    vec3 finalCol = mix(aces(col), uHazeColor, fog);

    gl_FragColor = vec4(finalCol, uAlpha);
}
