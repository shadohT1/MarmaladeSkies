#version 120
// 04_cyber_warp_grid.frag (v0.3)
// Smooth 3D raymarched Tron/Rez quantum lattice dome with monotonic audio forward surge,
// anti-aliased glowing beams, and horizon fog harmony.
// MarmaladeSkies haze 8 30 52 live  (starts at the horizon's average colour, then follows it)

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

vec3 aces(vec3 x) {
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
}

float hash21(vec2 p) {
    p = fract(p * vec2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return fract(p.x * p.y);
}

void main() {
    vec3 rd = normalize(vRay);

    // Horizon fog: exactly the haze colour at the horizon, where the far ground stands fully fogged, fading into the
    // sky's own colour over 12 degrees (rd.z 0.208). All of it is haze below, so nothing else is drawn there.
    float fog = max(exp(-max(rd.z, 0.0) * 6.5) * uHorizonBlend, (1.0 - smoothstep(0.0, 0.208, rd.z)) * min(uHorizonBlend * 4.0, 1.0));
    if (fog >= 1.0) {
        gl_FragColor = vec4(uHazeColor, uAlpha);
        return;
    }

    vec3 col = mix(vec3(0.025, 0.008, 0.06), vec3(0.004, 0.008, 0.024), smoothstep(-0.1, 0.7, rd.z));

    // Monotonic forward glide driven by uBassTime (surges cleanly on beats, never backs up)
    vec3 ro = vec3(0.0, uBassTime * 1.65, 0.45 * sin(uMidTime * 0.25));
    float zDist = 0.85;
    vec3 glowAccum = vec3(0.0);

    for (int i = 0; i < 34; i++) {
        vec3 p = ro + rd * zDist;

        float twist = zDist * (0.038 * sin(uMidTime * 0.18));
        p.xz = rot2(twist) * p.xz;

        vec3 cellId = floor(p / 2.4);
        vec3 q = mod(p + 1.2, 2.4) - 1.2;

        // Distance to the nearest bar, which runs along one of the axes, and to the node where the bars meet
        vec3 s = q * q;
        float dBar = sqrt(min(s.x + min(s.y, s.z), s.y + s.z)) - 0.025;
        float dNode = sqrt(s.x + s.y + s.z) - (0.095 + uBeat * 0.05);
        float d = max(min(dBar, dNode), 0.032);

        float bin = fract(abs(cellId.x * 0.13 + cellId.z * 0.19)) * 0.75;
        float spec = texture2D(iChannel0, vec2(bin, 0.25)).r;

        float packet = 0.5 + 0.5 * sin(p.y * 1.4 - uTrebleTime * 3.8 + hash21(cellId.xz) * 20.0);
        packet *= packet * packet;
        packet *= packet;

        float fade = exp(-zDist * 0.115) * smoothstep(0.85, 2.2, zDist);
        float barGlow = (0.006 / (d * d + 0.0055)) * fade;

        vec3 cyan = vec3(0.04, 0.88, 1.0);
        vec3 magenta = vec3(1.0, 0.16, 0.68);
        vec3 gold = vec3(1.0, 0.80, 0.24);

        vec3 beamCol = mix(cyan, magenta, smoothstep(0.15, 0.85, spec + 0.3 * sin(zDist * 0.18 - uMidTime * 0.6)));
        beamCol = mix(beamCol, gold, packet * (0.45 + uTreble * 0.8));

        float nodeBoost = (dNode < dBar) ? (1.35 + uBeat * 2.0) : 1.0;

        glowAccum += beamCol * barGlow * nodeBoost * (0.036 + spec * 0.085 + packet * 0.060 + uBeat * 0.045);

        zDist += d * 0.72 + 0.14;
        if (zDist > 26.0) break;
    }

    // Horizon energy wave ring
    float az = atan(rd.y, rd.x);
    float symU = clamp(abs(az) / 3.14159265, 0.0, 1.0);
    float wave = (texture2D(iChannel0, vec2(symU, 0.75)).r - 0.5) * 2.0;
    float hSpec = texture2D(iChannel0, vec2(symU * 0.72, 0.25)).r;
    float horizonRing = 0.0024 / (abs(rd.z - wave * 0.05) + 0.004);
    col += vec3(0.1, 0.95, 1.0) * horizonRing * (0.22 + hSpec * 0.75 + uBeat * 0.55);

    vec3 finalCol = mix(aces(col + glowAccum), uHazeColor, fog);

    gl_FragColor = vec4(finalCol, uAlpha);
}
