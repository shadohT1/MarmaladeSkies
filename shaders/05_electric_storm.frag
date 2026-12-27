#version 120
// 05_electric_storm.frag
// 3D volumetric storm clouds with monotonic drift, internal beat sheet lightning,
// crackling 3D fractal lightning bolts, and natural Tribes horizon fog blending.
// MarmaladeSkies haze 39 88 145 live  (starts at the horizon's average colour, then follows it)

uniform float iTime;
uniform sampler2D iChannel0;
uniform float uBass, uMid, uTreble, uEnergy, uBeat, uAlpha;
uniform float uBassTime, uMidTime, uTrebleTime, uBeatTime;
uniform vec3 uHazeColor;
uniform float uHorizonBlend;

varying vec3 vRay;

// Permutation hash: exact in 32-bit floats, so the clouds still look right after hours of drift.
vec4 permute(vec4 x) {
    return mod((x * 34.0 + 1.0) * x, 289.0);
}
vec2 permute(vec2 x) {
    return mod((x * 34.0 + 1.0) * x, 289.0);
}

float vnoise3(vec3 p) {
    vec3 i = mod(floor(p), 289.0);
    vec3 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    vec4 h = permute(permute(i.x + vec2(0.0, 1.0)).xyxy + i.y + vec4(0.0, 0.0, 1.0, 1.0));
    vec4 lo = fract(permute(h + i.z) / 41.0);
    vec4 hi = fract(permute(h + i.z + 1.0) / 41.0);
    vec4 z = mix(lo, hi, f.z);
    vec2 y = mix(z.xy, z.zw, f.y);
    return mix(y.x, y.y, f.x);
}

// Rises and falls back to zero within one cycle, so a new pattern can start unseen.
float strike(float phase) {
    return smoothstep(0.0, 0.12, phase) * (1.0 - smoothstep(0.3, 0.95, phase));
}

float fbm3(vec3 p) {
    float v = 0.0;
    float a = 0.52;
    for (int i = 0; i < 5; i++) {
        v += a * vnoise3(p);
        p = p * 2.05 + vec3(1.7, 3.2, 2.4);
        a *= 0.5;
    }
    return v;
}

vec3 aces(vec3 x) {
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
}

void main() {
    vec3 d = normalize(vRay);

    // Horizon fog: exactly the haze colour at the horizon, where the far ground stands fully fogged, fading into the
    // sky's own colour over 12 degrees (d.z 0.208). All of it is haze below, so nothing else is drawn there.
    float fog = max(exp(-max(d.z, 0.0) * 6.5) * uHorizonBlend, (1.0 - smoothstep(0.0, 0.208, d.z)) * min(uHorizonBlend * 4.0, 1.0));
    if (fog >= 1.0) {
        gl_FragColor = vec4(uHazeColor, uAlpha);
        return;
    }

    float t = iTime;

    vec3 col = mix(vec3(0.025, 0.03, 0.065), vec3(0.01, 0.014, 0.035), clamp(d.z * 0.8 + 0.2, 0.0, 1.0));

    // 1. Two-layer rolling 3D storm clouds advancing smoothly with uMidTime
    float skyMask = smoothstep(-0.18, 0.14, d.z);
    vec3 wind = vec3(uMidTime * 0.14, uMidTime * 0.07, uBassTime * 0.03);
    vec3 cloudP = d * (2.8 / (abs(d.z) + 0.42)) + wind;

    float c1 = fbm3(cloudP * 0.85);
    float c2 = fbm3(cloudP * 1.9 - wind * 1.5 + c1 * 0.9);
    float density = smoothstep(0.30, 0.82, c1 * 0.65 + c2 * 0.55);

    vec3 cloudDark = vec3(0.025, 0.028, 0.055);
    vec3 cloudRim = vec3(0.16, 0.21, 0.38);
    vec3 cloudCol = mix(cloudDark, cloudRim, smoothstep(0.42, 0.78, c2));

    // 2. Internal sheet-lightning flashes pulsing on bass/beats
    //    over a steady glow. Each flash lights its own part of the sky and fades out completely.
    float flashClock = uBeatTime * 1.8;
    float flashCell = fbm3(d * 2.4 + vec3(mod(floor(flashClock), 97.0) * 7.37, 0.0, 0.0));
    float sheet = smoothstep(0.46, 0.76, flashCell) * strike(fract(flashClock)) *
        (0.22 + uBass * 1.05 + uBeat * 2.4);
    vec3 flashTint = mix(vec3(0.35, 0.65, 1.0), vec3(0.82, 0.42, 1.0), clamp(uMid, 0.0, 1.0));
    float glow = 0.1 + uBass * 0.16;
    cloudCol += flashTint * (glow + sheet) * (0.35 + density * 0.9);

    col = mix(col, cloudCol, density * skyMask);

    // 3. Branching 3D fractal lightning arcs on beats & treble hits
    float boltEnergy = clamp(uBeat * 1.15 + uTreble * 0.85 + uBass * 0.35, 0.0, 1.8);
    if (boltEnergy > 0.15) {
        for (int i = 0; i < 3; i++) {
            float fi = float(i);
            float boltClock = uBeatTime * (2.2 + fi * 1.1) + t * (2.5 + fi);
            float snap = mod(floor(boltClock), 97.0);
            vec3 seed = vec3(snap * 3.17 + fi * 11.3, snap * 1.91, fi * 7.7);

            vec3 axis = normalize(vec3(
                sin(snap * 2.1 + fi * 2.4),
                cos(snap * 1.7 - fi * 3.1),
                0.35 + 0.5 * sin(snap * 0.9 + fi)
            ));
            vec3 refUp = (abs(axis.z) < 0.9) ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0);
            vec3 side = normalize(cross(axis, refUp));

            float along = dot(d, axis);
            float arcMask = smoothstep(-0.1, 0.55, along) * smoothstep(-0.05, 0.25, d.z);
            if (arcMask <= 0.0) continue; // the half of the sky behind the bolt

            float jitter = (fbm3(d * (4.5 + fi * 1.8) + seed) - 0.5) * 0.55;
            float perp = abs(dot(d, side) + jitter);
            float core = (0.0014 / (perp * perp + 0.00018)) * arcMask;
            float halo = exp(-perp * 14.0) * arcMask;

            float spec = texture2D(iChannel0, vec2(0.15 + fi * 0.25, 0.25)).r;
            float power = boltEnergy * (0.35 + spec * 0.95) * strike(fract(boltClock));

            vec3 boltCol = mix(vec3(0.45, 0.78, 1.0), vec3(0.92, 0.55, 1.0), fi * 0.35);
            col += vec3(0.92, 0.97, 1.0) * core * power * 0.055;
            col += boltCol * halo * power * 0.42;
        }
    }

    // 4. Electric horizon mist reacting to waveform
    float symU = clamp(abs(atan(d.y, d.x)) / 3.14159265, 0.0, 1.0);
    float wave = (texture2D(iChannel0, vec2(symU, 0.75)).r - 0.5) * 2.0;
    float mist = exp(-abs(d.z - 0.02 - wave * 0.04) * 18.0);
    col += vec3(0.18, 0.48, 0.95) * mist * (0.22 + uEnergy * 0.65);

    vec3 finalCol = mix(aces(col), uHazeColor, fog);

    gl_FragColor = vec4(finalCol, uAlpha);
}
