#version 120
// 07_solar_corona.frag (v0.3)
// 3D volumetric solar magnetic loops & plasma filaments with monotonic audio clocks
// and horizon fog blending.
// MarmaladeSkies haze 39 1 4  (the horizon's average colour: the world's fog fades into it, not the map's)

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

float gyroid(vec3 p) {
    return dot(sin(p), cos(p.yzx));
}

float coronaField(vec3 p, float t) {
    float v = 0.0;
    float a = 0.52;
    for (int i = 0; i < 4; i++) {
        p += vec3(sin(t * 0.42 + p.z), cos(t * 0.36 + p.x), sin(t * 0.30 + p.y)) * 0.32;
        v += a * abs(gyroid(p));
        p = p * 1.88 + vec3(2.1, 1.4, 3.3);
        a *= 0.5;
    }
    return v;
}

vec3 aces(vec3 x) {
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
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

    float tFlow = uBassTime * 0.45;

    vec3 d = rd;
    d.xy = rot2(uMidTime * 0.05) * d.xy;
    d.xz = rot2(0.28 * sin(uMidTime * 0.07)) * d.xz;

    float magLat = abs(d.z);
    float spec = texture2D(iChannel0, vec2(clamp(magLat * 0.72, 0.01, 0.85), 0.25)).r;
    float symAz = clamp(abs(atan(d.y, d.x)) / 3.14159265, 0.0, 1.0);
    float wave = (texture2D(iChannel0, vec2(symAz, 0.75)).r - 0.5) * 2.0;

    vec3 accum = vec3(0.0);
    for (int i = 0; i < 5; i++) {
        float fi = float(i);
        float shell = 1.6 + fi * 0.75;
        vec3 p = d * shell;

        float dipole = 1.0 - abs(d.z);
        p.xy = rot2(dipole * 1.35 + fi * 0.45 - uMidTime * 0.14) * p.xy;

        float f1 = coronaField(p + vec3(0.0, 0.0, tFlow * 0.65), tFlow);
        float f2 = coronaField(p * 1.45 - vec3(f1 * 0.65), tFlow * 1.15);

        float loop = 0.025 / (f2 * f2 + 0.018);
        float strand = exp(-abs(f1 - 0.55 - wave * 0.10) * 10.0);

        float heat = clamp(loop * 0.22 + spec * 0.45 + uBeat * 0.35, 0.0, 1.4);
        vec3 molten = mix(vec3(0.55, 0.04, 0.08), vec3(1.0, 0.38, 0.04), clamp(heat, 0.0, 1.0));
        molten = mix(molten, vec3(1.0, 0.92, 0.65), smoothstep(0.55, 1.25, heat));
        molten = mix(molten, vec3(0.25, 0.72, 1.0), clamp(uTreble * 0.55 * strand, 0.0, 0.75));

        float weight = (1.0 - fi * 0.14);
        accum += molten * (loop * 0.085 + strand * 0.28) * weight * (0.48 + uBass * 0.65 + spec * 0.7 + uBeat * 0.55);
    }

    vec3 bg = vec3(0.02, 0.005, 0.012);
    vec3 col = mix(aces(bg + accum * 1.45), uHazeColor, fog);

    gl_FragColor = vec4(col, uAlpha);
}
