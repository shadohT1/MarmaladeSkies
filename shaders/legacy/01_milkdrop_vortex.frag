#version 120
// Classic MilkDrop-style iterative warp + decay feedback vortex.
// Uses uPrevFrame (ping-pong FBO) and projects onto the 3D sky dome (or cube/screen).
// MarmaladeSkies haze 27 35 43 live  (starts at the horizon's average colour, then follows it through every hue)

uniform float iTime;
uniform float iTimeDelta;
uniform vec2 iResolution;
uniform sampler2D iChannel0;  // row 0 (y=0.25) = FFT spectrum, row 1 (y=0.75) = waveform
uniform sampler2D uPrevFrame; // previous frame feedback buffer
uniform float uBass, uMid, uTreble, uEnergy, uBeat;

varying vec2 vUv;

vec3 hsv2rgb(vec3 c) {
    vec4 K = vec4(1.0, 2.0 / 3.0, 1.0 / 3.0, 3.0);
    vec3 p = abs(fract(c.xxx + K.xyz) * 6.0 - K.www);
    return c.z * mix(K.xxx, clamp(p - K.xxx, 0.0, 1.0), c.y);
}

void main() {
    float dt = clamp(iTimeDelta, 0.0002, 0.05);
    float step60 = dt * 60.0;
    vec2 p = vUv - 0.5;
    float r = length(p);
    float a = atan(p.y, p.x);

    // MilkDrop-style per-frame zoom + spiral twist + organic sine warp
    float zoom = 1.0 - (0.018 + uBass * 0.035 + uBeat * 0.03) * step60;
    float rot = (0.007 + uMid * 0.018) * sin(iTime * 0.37) * step60;
    float cs = cos(rot), sn = sin(rot);

    vec2 wp = mat2(cs, -sn, sn, cs) * (p * zoom);
    wp += 0.004 * step60 * vec2(
        sin(wp.y * 10.0 + iTime * 1.4 + uBass * 4.0),
        cos(wp.x * 10.0 - iTime * 1.1 + uMid * 4.0)
    );

    // Subtle RGB chromatic trail offset on beats
    vec2 prevUv = wp + 0.5;
    vec2 chroma = normalize(p + vec2(1e-4)) * (0.0015 + uBeat * 0.004) * step60;
    vec3 prev;
    prev.r = texture2D(uPrevFrame, prevUv + chroma).r;
    prev.g = texture2D(uPrevFrame, prevUv).g;
    prev.b = texture2D(uPrevFrame, prevUv - chroma).b;

    // Frame-rate independent decay
    float decay = pow(0.945, step60);
    vec3 col = prev * decay;

    // Audio-reactive polar waveform ring (mirrored/periodic so 0 and 2*pi meet seamlessly)
    float rotA = a + iTime * 0.2;
    float symAng = 0.5 + 0.5 * cos(rotA);
    float specAng = abs(atan(sin(rotA), cos(rotA))) / 3.14159265;
    float wave = (texture2D(iChannel0, vec2(symAng, 0.75)).r - 0.5) * 2.0;
    float spec = texture2D(iChannel0, vec2(specAng * 0.8, 0.25)).r;

    float ringR = 0.20 + 0.07 * sin(a * 3.0 + iTime * 1.2) + wave * (0.08 + uEnergy * 0.08) + spec * 0.09;
    float ringDist = abs(r - ringR);
    float ringGlow = exp(-ringDist * 75.0) * (0.7 + uBass * 1.1 + uBeat * 0.9);

    // Secondary treble starburst ring
    float starR = 0.34 + 0.04 * cos(a * 6.0 - iTime * 1.8) + uTreble * 0.07;
    float starGlow = exp(-abs(r - starR) * 90.0) * (0.25 + uTreble * 1.2);

    // Smooth periodic hue around the circle (no wrap discontinuity)
    vec3 c1 = hsv2rgb(vec3(fract(iTime * 0.05 + 0.18 * sin(rotA) + uBass * 0.15), 0.85, 1.0));
    vec3 c2 = hsv2rgb(vec3(fract(iTime * 0.05 + 0.55 - r * 0.6 + 0.12 * cos(a * 2.0)), 0.9, 1.0));

    vec3 emit = c1 * ringGlow * 0.32 + c2 * starGlow * 0.24;

    // Gentle beat core bloom
    float core = exp(-r * 14.0) * (0.10 + uBeat * 0.55);
    emit += mix(c1, vec3(1.0), 0.35) * core * 0.28;

    col += emit * step60;
    col = min(col, vec3(3.0));

    gl_FragColor = vec4(col, 1.0);
}
