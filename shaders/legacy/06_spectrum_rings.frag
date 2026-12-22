#version 120
// Clean, high-contrast 3D Radial Spectrum Cathedral sky.
// Dark background so discs, flags, and players stay super readable while still pulsing to music.
// MarmaladeSkies haze 22 31 61 (the horizon glow's average round the sky: the world's fog fades into it, not the map's)

uniform float iTime;
uniform sampler2D iChannel0;
uniform float uBass, uMid, uTreble, uEnergy, uBeat, uAlpha;
uniform vec3 uHazeColor;
uniform float uHorizonBlend;

varying vec3 vRay;

void main() {
    vec3 d = normalize(vRay);
    float az = atan(d.y, d.x);
    float el = asin(clamp(d.z, -1.0, 1.0));
    float zenithAngle = acos(clamp(d.z, -1.0, 1.0)); // 0 straight up, pi/2 horizon

    // Clean dark midnight dome
    vec3 col = mix(vec3(0.015, 0.02, 0.045), vec3(0.005, 0.008, 0.02), smoothstep(-0.1, 0.8, d.z));

    // Radial FFT equalizer bars encircling the zenith overhead
    float normAz = fract(az / 6.2831853 + 0.5);
    float mirAz = abs(normAz * 2.0 - 1.0); // symmetric 0..1 around sky
    float bin = floor(mirAz * 48.0) / 48.0;
    float spec = texture2D(iChannel0, vec2(bin * 0.72, 0.25)).r;

    // Bar ring between elevation 0.35 and 0.95 rad
    float ringInner = 0.55 - spec * 0.32;
    float ringOuter = 0.55 + spec * 0.38;
    float inBar = smoothstep(ringInner - 0.012, ringInner + 0.012, zenithAngle) *
                  (1.0 - smoothstep(ringOuter - 0.012, ringOuter + 0.012, zenithAngle));
    float segGap = smoothstep(0.08, 0.22, fract(mirAz * 48.0)) *
                   (1.0 - smoothstep(0.78, 0.92, fract(mirAz * 48.0)));

    vec3 barCol = mix(vec3(0.05, 0.75, 1.0), vec3(1.0, 0.2, 0.65), clamp(bin * 1.2 + uBeat * 0.4, 0.0, 1.0));
    col += barCol * inBar * segGap * (0.45 + spec * 0.9 + uBeat * 0.4);

    // Expanding beat shockwave ring from straight overhead
    float pulseR = fract(iTime * 0.35) * 1.45;
    float shock = exp(-abs(zenithAngle - pulseR) * 45.0) * (1.0 - pulseR / 1.5);
    col += vec3(0.3, 0.9, 1.0) * shock * (0.15 + uBass * 0.75 + uBeat * 0.9);

    // Soft midnight-blue glow over the last 12 degrees above the horizon (d.z 0.208), and the horizon fog: exactly
    // the haze colour at the horizon, where the far ground stands fully fogged. Under the ribbon, so it stays crisp.
    float low = 1.0 - smoothstep(0.0, 0.208, d.z);
    col += vec3(0.07, 0.09, 0.19) * low;
    col = mix(col, uHazeColor, low * min(uHorizonBlend * 4.0, 1.0));

    // Subtle crisp waveform ribbon right above the horizon (seamless)
    float wave = (texture2D(iChannel0, vec2(mirAz, 0.75)).r - 0.5) * 2.0;
    float waveEl = 0.08 + wave * (0.06 + uEnergy * 0.06);
    float waveLine = exp(-abs(el - waveEl) * 95.0);
    col += vec3(0.2, 1.0, 0.75) * waveLine * (0.35 + uEnergy * 0.95);

    // Zenith core glow
    col += vec3(0.4, 0.2, 0.9) * exp(-zenithAngle * 6.5) * (0.25 + uBass * 0.6 + uBeat * 0.6);

    gl_FragColor = vec4(col, uAlpha);
}
