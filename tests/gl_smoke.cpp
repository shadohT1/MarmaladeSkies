// Build with x86 MSVC alongside audio.cpp. Run from the repo root.
#define MARMALADE_TEST 1
#include "../MarmaladeSkies.cpp"

#include <cmath>

static void require(bool ok, const char* message) {
	if (!ok) {
		fprintf(stderr, "GL smoke: %s\n", message);
		exit(1);
	}
}

static void requireNoGlError(const char* operation) {
	GLenum error = glGetError();
	if (error != GL_NO_ERROR) {
		fprintf(stderr, "GL smoke: %s raised GL error 0x%04x\n", operation, (unsigned)error);
		exit(1);
	}
}

static void requireLoadedShaders() {
	require(gFboReady && gProjectProg, "feedback and projection are unavailable");
	require(gShaders.size() == 30, "expected all 30 bundled shaders to link");
	size_t legacyCount = 0;
	for (const ShaderEntry& shader : gShaders) {
		require(shader.program != 0, "loaded shader has no program");
		if (shader.name.compare(0, 7, "legacy/") == 0) ++legacyCount;
	}
	require(legacyCount == 6, "expected six bundled legacy shaders");
	requireNoGlError("shader and framebuffer initialization");
}

static void checkFeedback(char* camera, int frames) {
	const int pair = gActivePair;
	require(gPairFrame[pair] == 0, "new feedback history did not start at frame zero");
	for (int frame = 0; frame < frames; ++frame) {
		const int previousPing = gPairPing[pair];
		renderMarmaladeSkies(camera);
		require(gPairPing[pair] != previousPing, "feedback ping-pong did not advance");
		require(gPairFrame[pair] == frame + 1, "feedback frame counter did not advance once");
		requireNoGlError("bundled feedback draw");
	}

	std::vector<float> pixels(4 * FBO_SIZE * FBO_SIZE);
	glfn.glBindFramebuffer(GL_FRAMEBUFFER, gFbo[gPairPing[pair]]);
	glReadPixels(0, 0, FBO_SIZE, FBO_SIZE, GL_RGBA, GL_FLOAT, pixels.data());
	glfn.glBindFramebuffer(GL_FRAMEBUFFER, 0);
	requireNoGlError("feedback readback");
	bool drewColor = false;
	for (size_t i = 0; i < pixels.size(); ++i) {
		require(std::isfinite(pixels[i]), "feedback contains a nonfinite value");
		require(pixels[i] >= 0.0f && pixels[i] <= 3.0f, "feedback outside expected HDR range");
		if (i % 4 != 3 && pixels[i] > 0.0f) drewColor = true;
	}
	if (gFboHdr) require(drewColor, "bundled feedback shader did not write color");
}

// The next frame, `sec` seconds after the last one, however long the test itself takes.
static void renderAfter(char* camera, double sec) {
	QueryPerformanceCounter(&gLastTime);
	gLastTime.QuadPart -= (LONGLONG)(sec * (double)gFreq.QuadPart);
	renderMarmaladeSkies(camera);
}

// At 60 or 120 FPS half the frames come a hair early. That must not hold a sky still for a frame at random.
static void checkEvenPace() {
	const struct { float fps; int every; } screens[] = { { 60.0f, 1 }, { 120.0f, 2 }, { 75.0f, 2 } }; // 75: still never more than 60 a second
	for (const auto& s : screens) {
		gPairAccumDt[0] = 0.0;
		for (int frame = 1; frame <= 120; ++frame) {
			float dt = 1.0f / s.fps + (float)(frame % 3 - 1) * 0.0005f;
			require(updateDue(0, frame, dt, false, 60.0f) == (frame % s.every == 0), "a sky moves unevenly at 60, 75 or 120 FPS");
		}
	}
	gPairAccumDt[0] = 0.0;
}

static void addFixtureShader(const char* name, const char* fragment) {
	ShaderEntry shader = {};
	shader.name = name;
	shader.program = linkProgram(VERTEX_SHADER_120_SRC, fragment, name);
	require(shader.program != 0, "fixture shader did not link");
	populateUniforms(shader);
	gShaders.push_back(shader);
}

static void checkPixel(char* camera, const char* operation, float red, float green, float blue) {
	glClearColor(0.125f, 0.25f, 0.375f, 0.75f);
	glClear(GL_COLOR_BUFFER_BIT);
	renderMarmaladeSkies(camera);
	unsigned char pixel[4] = {};
	glReadPixels(8, 8, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
	requireNoGlError(operation);
	const float expected[3] = { red, green, blue };
	for (int i = 0; i < 3; ++i) {
		if (fabsf((float)pixel[i] - 255.0f * expected[i]) > 3.0f) {
			fprintf(stderr, "GL smoke: %s channel %d expected %.1f, read %u\n",
				operation, i, 255.0f * expected[i], (unsigned)pixel[i]);
			exit(1);
		}
	}
}

static void checkCompositing(char* camera) {
	// Use an FBO so a hidden window's default framebuffer pixel ownership is irrelevant.
	GLuint target = 0, color = 0;
	glGenTextures(1, &color);
	glBindTexture(GL_TEXTURE_2D, color);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 17, 17, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
	glfn.glGenFramebuffers(1, &target);
	glfn.glBindFramebuffer(GL_FRAMEBUFFER, target);
	glfn.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, color, 0);
	require(glfn.glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE,
		"fixture framebuffer incomplete");
	glViewport(0, 0, 17, 17);
	glDisable(GL_DITHER);
	glTexCoord2f(0.375f, 0.625f);
	for (int i = 0; i < (int)gShaders.size(); ++i) {
		switchToShader(i);
		renderMarmaladeSkies(camera);
		requireNoGlError(gShaders[i].name.c_str());
	}
	GLfloat uv[4] = {};
	glGetFloatv(GL_CURRENT_TEXTURE_COORDS, uv);
	require(uv[0] == 0.375f && uv[1] == 0.625f, "changed fixed-function texture coordinates");

	const int first = (int)gShaders.size();
	addFixtureShader("test_ray",
		"#version 120\n"
		"varying vec3 vRay; uniform float uAlpha;\n"
		"void main() { gl_FragColor = vec4(0.25 + 0.25 * vRay.x, 0.50, 0.125, uAlpha); }\n");
	addFixtureShader("test_constant",
		"#version 120\n"
		"uniform float uAlpha; uniform int iFrame;\n"
		"void main() { gl_FragColor = vec4(0.75, iFrame == 0 ? 0.25 : 0.50, 0.50, uAlpha); }\n");
	switchToShader(first);

	gAlpha = 0.0f;
	checkPixel(camera, "zero alpha", 0.125f, 0.25f, 0.375f);
	gAlpha = 1.0f;
	checkPixel(camera, "opaque forward camera", 0.25f, 0.50f, 0.125f);
	const float quarterTurn[9] = { 0, -1, 0, 1, 0, 0, 0, 0, 1 };
	memcpy(camera + 0x74, quarterTurn, sizeof(quarterTurn));
	checkPixel(camera, "opaque rotated camera", 0.50f, 0.50f, 0.125f);
	gAlpha = 0.5f;
	checkPixel(camera, "half alpha normal", 0.3125f, 0.375f, 0.25f);
	gBlendMode = 1;
	checkPixel(camera, "half alpha additive", 0.375f, 0.50f, 0.4375f);

	// Hold the fade near its midpoint despite the real render clock.
	gFadeSec = 1000.0f;
	switchToShader(first + 1);
	gFadeT = 0.5f;
	gBlendMode = 0;
	checkPixel(camera, "midpoint normal crossfade on incoming frame zero", 0.375f, 0.3125f, 0.34375f);
	gBlendMode = 1;
	checkPixel(camera, "midpoint additive crossfade on incoming frame one", 0.4375f, 0.50f, 0.53125f);
	require(gPairFrame[gPrevPair] == 7 && gPairFrame[gActivePair] == 2,
		"outgoing and incoming shader ages must advance independently");

	ShaderEntry toy = {};
	toy.name = "test_projected";
	toy.project2D = toy.isShadertoy = true;
	std::string src = std::string(SHADERTOY_HEADER_SRC) +
		"void mainImage(out vec4 c, in vec2 p){ c = vec4(p / iResolution.xy, 0.75, 1.0); }\n" +
		SHADERTOY_FOOTER_SRC;
	toy.program = linkProgram(VERTEX_SHADER_330_SRC, src.c_str(), toy.name.c_str());
	require(toy.program != 0, "projected Shadertoy failed to link");
	populateUniforms(toy);
	gShaders.push_back(toy);
	gBlendMode = 0;
	gAlpha = 1.0f;
	gFadeSec = 0.0f;
	switchToShader(first + 2);
	checkPixel(camera, "projected Shadertoy", 0.50f, 0.50f, 0.75f);
	// UV debug view isolates the mapping from animation, bloom and ray tracing.
	const float identityCamera[9] = { 1,0,0, 0,1,0, 0,0,1 };
	memcpy(camera + 0x74, identityCamera, sizeof(identityCamera));
	checkPixel(camera, "screen stays centered after yaw", 0.50f, 0.50f, 0.75f);
	gProjection = 0;
	gHorizonBlend = 0;
	checkPixel(camera, "level dome view samples top rim", 0.50f, 0.99f, 0.75f);
	const float zenith[9] = { 1,0,0, 0,0,1, 0,-1,0 };
	memcpy(camera + 0x74, zenith, sizeof(zenith));
	checkPixel(camera, "zenith samples image center", 0.50f, 0.50f, 0.75f);
	memcpy(camera + 0x74, identityCamera, sizeof(identityCamera));
	gProjection = 2;
	gHorizonBlend = 0.35f;
	printf("Projection UV debug passed: screen center fixed, dome center at zenith.\n");
	// Round-trip directions through the cached sky at a known camera and tilt.
	ShaderEntry world = {};
	world.name = "direction_debug";
	world.worldSky = true;
	world.elevation = 16;
	world.width = 512;
	world.height = 256;
	world.updateHz = 1;
	ToyPass direction = {};
	direction.slot = 4;
	direction.isShadertoy = true;
	std::string diagnostic = SHADERTOY_HEADER_SRC + SKY_RAY_SRC +
		"void main() { gl_FragColor = vec4(0.5 + 0.5 * msSkyRay(gl_FragCoord.xy / iResolution.xy), 1.0); }\n";
	direction.program = linkProgram(VERTEX_SHADER_330_SRC, diagnostic.c_str(), "direction_debug");
	require(direction.program != 0, "direction debug link");
	populateUniforms(direction);
	direction.locFrameRate = -1;
	for (auto& loc : direction.locChannel) loc = -1;
	world.passes.push_back(direction);
	gShaders.push_back(world);
	switchToShader((int)gShaders.size() - 1);
	gHorizonBlend = 0;
	checkPixel(camera, "world level", 0.5f, 0.36218f, 0.01937f);
	const float aimed[9] = { 1,0,0, 0,0.961262f,0.275637f, 0,-0.275637f,0.961262f };
	memcpy(camera + 0x74, aimed, sizeof(aimed));
	checkPixel(camera, "world center at 16 degrees", 0.5f, 0.5f, 0);
	memcpy(camera + 0x74, quarterTurn, sizeof(quarterTurn));
	checkPixel(camera, "world quarter turn", 1, 0.5f, 0.5f);
	require(gPairFrame[gActivePair] == 1, "camera motion advanced cached graph");
	// Direction-only debug texture. Compare neighboring ray angles with all
	// star, lensing, feedback and bloom terms absent.
	glfn.glBindFramebuffer(GL_FRAMEBUFFER, gToyTargets[gActivePair].slots[4].fbo);
	std::vector<float> rays(512 * 4);
	glReadPixels(0, 128, 512, 1, GL_RGBA, GL_FLOAT, rays.data());
	glfn.glBindFramebuffer(GL_FRAMEBUFFER, target);
	for (int degrees : { 0, 45, 90, 135 }) {
		int x = 256;
		while (x < 510 && atan2f(rays[4*x]-0.5f,0.5f-rays[4*x+2]) < degrees*0.017453293f) ++x;
		float dx = rays[4*x]-rays[4*x-4], dz = rays[4*x+2]-rays[4*x-2];
		printf("Ray debug %d deg: %.3f degrees per texel at width 1024\n", degrees, 57.29578f*sqrtf(dx*dx+dz*dz));
	}
	requireNoGlError("ray debug");
	memcpy(camera + 0x74, identityCamera, sizeof(identityCamera));
	require(loadToyFolder("tests\\toy", "display_debug") && gShaders.back().program, "custom sky display");
	gShaders.back().updateHz = 1;
	switchToShader((int)gShaders.size() - 1);
	checkPixel(camera, "display samples Image and resolution", 0.25f, 0.5f, 0.5f);
	memcpy(camera + 0x74, quarterTurn, sizeof(quarterTurn));
	checkPixel(camera, "live display ray after yaw", 0.25f, 1.0f, 0.5f);
	require(gPairFrame[gActivePair] == 1, "display reran graph during yaw");
	memcpy(camera + 0x74, identityCamera, sizeof(identityCamera));
	gHorizonBlend = 0.35f;
	gFadeSec = 2.0f;
	for (int index : { 1, 5, first + 2, first, 1 }) {
		switchToShader(index);
		renderMarmaladeSkies(camera);
		require(gActivePair != gPrevPair && gPairFrame[gActivePair] == 1,
			"rapid switch lost fresh history");
		requireNoGlError("rapid feedback/2D/3D transition");
	}

	glfn.glBindFramebuffer(GL_FRAMEBUFFER, 0);
	glfn.glDeleteFramebuffers(1, &target);
	glDeleteTextures(1, &color);
	requireNoGlError("fixture cleanup");
}

static void toyPixel(int pair, int slot, int x, int y, float* pixel) {
	glfn.glBindFramebuffer(GL_FRAMEBUFFER, gToyTargets[pair].slots[slot].fbo);
	glReadPixels(x, y, 1, 1, GL_RGBA, GL_FLOAT, pixel);
	glfn.glBindFramebuffer(GL_FRAMEBUFFER, 0);
	requireNoGlError("multipass pixel read");
}

// Run the live graph at fixed time steps. Warm up feedback, then overlap
// the tail with the head so the last frame leads directly into the first.
static void bakeLoop(ShaderEntry sh) {
	const int frames = sh.loopFrames, hz = sh.updateHz;
	const int bytes = sh.width * sh.height * 4;
	int blend = (std::min)(frames / 2, (std::max)(1, hz / 2));
	blend = (std::min)(blend, 32 * 1024 * 1024 / bytes);
	const std::string dest = sh.path + "\\Image.rgba", temp = dest + ".tmp";
	FILE* file = NULL;
	require(!fopen_s(&file, temp.c_str(), "wbx"), "cannot create new Image.rgba.tmp");
	std::vector<unsigned char> head(bytes * blend), pixels(bytes);
	const double saved = gElapsed;
	const GLint vp[] = {0, 0, 32, 32};
	const float fwd[] = {0,1,0}, right[] = {1,0,0}, up[] = {0,0,1}, haze[] = {0,0,0};
	sh.loopFrames = sh.updateHz = 0; // drive live passes directly
	for (int frame = 0; frame < hz + blend + frames; ++frame) {
		gElapsed = (double)frame / hz;
		require(renderToy(sh, 0, frame, 1.f/hz, vp, 0, 1, false, fwd, right, up, haze), "bake pass");
		if (frame < hz) continue;
		glfn.glBindFramebuffer(GL_FRAMEBUFFER, gToyTargets[0].slots[4].fbo);
		glReadPixels(0, 0, sh.width, sh.height, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
		glfn.glBindFramebuffer(GL_FRAMEBUFFER, 0);
		requireNoGlError("bake readback");
		const int i = frame - hz;
		if (i < blend) {
			memcpy(head.data() + i * bytes, pixels.data(), bytes);
			continue;
		}
		if (i >= frames) {
			const unsigned char* start = head.data() + (i - frames) * bytes;
			const int weight = i - frames + 1;
			for (int j = 0; j < bytes; ++j)
				pixels[j] = (unsigned char)(((blend-weight)*pixels[j] + weight*start[j] + blend/2) / blend);
		}
		require(fwrite(pixels.data(), 1, bytes, file) == (size_t)bytes, "loop write failed");
	}
	gElapsed = saved;
	releaseToyTargets(0, true);
	require(fclose(file) == 0 && MoveFileExA(temp.c_str(), dest.c_str(), MOVEFILE_REPLACE_EXISTING),
		"cannot publish completed Image.rgba");
	printf("Baked %d frames at %d Hz, %d-frame overlap, %d bytes.\n", frames, hz, blend, frames * bytes);
}

static void checkLoop(const ShaderEntry& sh) {
	const GLint vp[] = {0, 0, 32, 32};
	const float fwd[] = {0,1,0}, right[] = {1,0,0}, up[] = {0,0,1}, haze[] = {0,0,0};
	const double saved = gElapsed;
	std::vector<unsigned char> first(sh.width * sh.height * 4), pixels(first.size());
	auto draw = [&](int frame, double time, bool changed, int index) {
		gElapsed = time / sh.updateHz;
		require(renderToy(sh, 0, frame, 0.001f, vp, 0, 1, false, fwd, right, up, haze) == changed,
			"unexpected loop update");
		auto& t = gToyTargets[0];
		require(t.loopIndex == index && !t.slots[0].fbo && !t.slots[4].fbo, "loop index or allocation");
		glfn.glActiveTexture(GL_TEXTURE0);
		glBindTexture(GL_TEXTURE_2D, t.slots[4].texture);
		glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
		requireNoGlError("loop readback");
		require(pixels == t.pixels, "loop texture upload");
	};
	draw(0, 0, true, 0);
	first = pixels;
	draw(1, 0.5, false, 0);
	draw(1, sh.loopFrames - 0.5, true, sh.loopFrames - 1);
	require(first != pixels, "loop did not animate");
	draw(2, sh.loopFrames + 0.25, true, 0);
	require(first == pixels, "loop failed to wrap");
	releaseToyTargets(0, true);
	gElapsed = saved;
	printf("Loop upload, cache, skip, wrap and cleanup passed.\n");
}

static void checkToy(char* camera, const char* folder, bool bake) {
	ShaderEntry invalid = {};
	require(!parseToyMap("size 32 32\nA - - - -\nImage D - - -", invalid), "accepted missing D");
	ShaderEntry noRate = {}, oversized = {};
	require(!parseToyMap("size 32 32\nloop 2\nA - - - -\nImage A - - -", noRate), "loop without refresh");
	require(!parseToyMap("size 2048 2048\nrefresh 30\nloop 128\nA - - - -\nImage A - - -", oversized),
		"loop byte count overflows 32-bit offsets");
	const int first = (int)gShaders.size();
	scanToyFolders("tests");
	require((int)gShaders.size() == first + 1 && gShaders.back().name == "toy", "folder discovery");
	gFadeSec = 0;
	switchToShader(first);
	glfn.glActiveTexture(GL_TEXTURE0 + 3);
	glBindTexture(GL_TEXTURE_2D, gAudioTex);
	renderMarmaladeSkies(camera);
	GLint unit = 0, bound = 0;
	glGetIntegerv(GL_ACTIVE_TEXTURE, &unit);
	glGetIntegerv(GL_TEXTURE_BINDING_2D, &bound);
	require(unit == GL_TEXTURE0 + 3 && (GLuint)bound == gAudioTex, "unit 3 leaked");
	float p[4];
	toyPixel(gActivePair, 4, 0, 0, p);
	require(p[0] == 0 && p[1] == 1 && p[2] == 515 && p[3] == 7391, "frame zero wiring, resolution or alpha");
	renderMarmaladeSkies(camera);
	toyPixel(gActivePair, 4, 0, 0, p);
	require(p[0] == 6 && p[1] == 3 && p[2] == 515 && p[3] == 7392, "frame one feedback");
	require(loadToyFolder("tests\\toy", "second"), "second fixture");
	gFadeSec = 1000;
	switchToShader(first + 1);
	renderMarmaladeSkies(camera);
	toyPixel(gActivePair, 4, 0, 0, p);
	require(p[0] == 0 && p[1] == 1 && p[3] == 7391, "incoming multipass history");
	toyPixel(gPrevPair, 4, 0, 0, p);
	require(p[0] == 10 && p[1] == 6 && p[3] == 7393, "outgoing multipass history");
	gReloadPending = true;
	require(ensureGLReady() && !gToyTargets[0].idle && !gToyTargets[1].idle, "multipass reload cleanup");
	gFadeSec = 0;
	scanToyFolders("tests");
	switchToShader((int)gShaders.size() - 1);
	renderMarmaladeSkies(camera);
	toyPixel(gActivePair, 4, 0, 0, p);
	require(p[0] == 0 && p[1] == 1 && p[3] == 7391, "stale feedback after reload");
	printf("Multipass routing, feedback, crossfade and restart passed.\n");
	if (!folder || !*folder) return;
	if (bake) {
		require(loadToyFolder(folder, "bake", true) && gShaders.back().loopFrames, "expected a loop preset");
		bakeLoop(gShaders.back());
	}
	require(loadToyFolder(folder, "external"), "could not compile external passes");
	if (gShaders.back().loopFrames) {
		checkLoop(gShaders.back());
		return;
	}
	switchToShader((int)gShaders.size() - 1);
	const auto& sh = gShaders.back();
	for (int frame = 0; frame < 8; ++frame) {
		// Advance the optional refresh clock without sleeping or measuring GPU time.
		if (sh.updateHz && frame) gToyTargets[gActivePair].sinceUpdate = 1.0 / sh.updateHz;
		renderMarmaladeSkies(camera);
		require(gPairFrame[gActivePair] == frame + 1, "external frame");
		if (frame > 1 && frame < 7) continue;
		for (auto& pass : sh.passes) {
			std::vector<float> pixels(sh.width * sh.height * 4);
			glfn.glBindFramebuffer(GL_FRAMEBUFFER, gToyTargets[gActivePair].slots[pass.slot].fbo);
			glReadPixels(0, 0, sh.width, sh.height, GL_RGBA, GL_FLOAT, pixels.data());
			glfn.glBindFramebuffer(GL_FRAMEBUFFER, 0);
			requireNoGlError("external pass");
			float peak = 0;
			for (size_t i = 0; i < pixels.size(); ++i) {
				require(std::isfinite(pixels[i]), "nonfinite external output");
				if (i % 4 != 3 && pixels[i] > peak) peak = pixels[i];
			}
			printf("frame %d %c peak RGB %g\n", frame, "ABCDI"[pass.slot], peak);
			if (pass.slot == 1 && sh.width >= 19)
				printf("B[13].w=%g B[14].w=%g B[17].xy=%g,%g\n", pixels[55], pixels[59], pixels[68], pixels[69]);
			if (pass.slot == 3 && sh.width > 1)
				printf("D upper-right metadata %g %g frame %g, sentinel %g\n",
					pixels[pixels.size()-4], pixels[pixels.size()-3], pixels.back(), pixels[pixels.size()-5]);
			if (frame == 7 && pass.slot == 4) require(peak > 0, "black external Image");
		}
	}
}

// The cached sky must point the right way from every camera, hold still between updates
// while the camera turns, and redraw early, but not every frame, when the camera leaves it.
static void checkViewCache(char* camera) {
	GLuint target = 0, color = 0;
	glGenTextures(1, &color);
	glBindTexture(GL_TEXTURE_2D, color);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 256, 256, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
	glfn.glGenFramebuffers(1, &target);
	glfn.glBindFramebuffer(GL_FRAMEBUFFER, target);
	glfn.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, color, 0);
	glViewport(0, 0, 256, 256);

	addFixtureShader("test_view_dir",
		"#version 120\n"
		"varying vec3 vRay; uniform float uAlpha;\n"
		"void main() { gl_FragColor = vec4(normalize(vRay) * 0.5 + 0.5, uAlpha); }\n");
	gShaders.back().useViewCache = true;
	gShaders.back().viewQuality = 50;
	gSkyRate = 10;
	gFadeSec = 0.0f;
	gBlendMode = 0;
	gAlpha = 1.0f;
	switchToShader((int)gShaders.size() - 1);
	const int& frame = gPairFrame[gActivePair];

	// Compares the corner pixel checkPixel reads, so the whole projection is covered.
	const SkyView& view = gSkyView[gActivePair];
	auto look = [&](const float m[9], const char* what) {
		memcpy(camera + 0x74, m, 9 * sizeof(float));
		// A redraw takes a few frames; the old picture stays up until it is complete.
		const int shownBefore = view.front;
		int frames = 0;
		do {
			renderAfter(camera, 0.001);
			++frames;
			require(!view.drawing || view.front == shownBefore, "a partial redraw was shown");
		} while (view.drawing && frames < 100);
		require(!view.drawing, "a redraw never finished");
		if (frame > 1 && view.front != shownBefore)
			require(frames > 1, "a redraw was not spread over frames");
		const float s = 8.5f / 128.0f - 1.0f;
		float d[3], len = 0.0f;
		for (int i = 0; i < 3; ++i) {
			d[i] = m[3 + i] + s * (m[i] + m[6 + i]);
			len += d[i] * d[i];
		}
		len = sqrtf(len);
		checkPixel(camera, what, 0.5f + 0.5f * d[0] / len, 0.5f + 0.5f * d[1] / len, 0.5f + 0.5f * d[2] / len);
	};
	const float views[5][9] = {
		{  1, 0, 0,   0, 1, 0,   0, 0, 1 },
		{ -1, 0, 0,   0,-1, 0,   0, 0, 1 },
		{  0,-1, 0,   1, 0, 0,   0, 0, 1 },
		{  1, 0, 0,   0, 0, 1,   0,-1, 0 },
		{  0.7071068f,-0.7071068f,0,  0.5773503f,0.5773503f,0.5773503f,  -0.4082483f,-0.4082483f,0.8164966f },
	};
	for (int v = 0; v < 5; ++v) {
		gPairAccumDt[gActivePair] = 1.0 / 60.0;
		look(views[v], "cached view direction");
		require(frame == v + 1, "turning away did not redraw the cached view");
	}
	gPairAccumDt[gActivePair] = 0.0;
	memcpy(camera + 0x74, views[0], sizeof(views[0]));
	renderAfter(camera, 0.001);
	require(frame == 5, "a fast turn redrew the sky more than 60 times a second");
	gPairAccumDt[gActivePair] = 1.0 / 60.0;
	require(gSkyView[gActivePair].width == 144, "shader quality did not scale the cached view");
	look(views[0], "cached view reset");
	gPairAccumDt[gActivePair] = 0.0;
	const int held = frame;
	const float c = cosf(0.02f), s = sinf(0.02f);
	const float turned[9] = { c, s, 0, -s, c, 0, 0, 0, 1 };
	look(turned, "cached view after a small turn");
	require(frame == held, "a small turn redrew the sky before its next update");

	// Strips drawn on later frames must use the time of the redraw's start: no seams.
	addFixtureShader("test_view_time",
		"#version 120\n"
		"varying vec3 vRay; uniform float iTime;\n"
		"void main() { gl_FragColor = vec4(fract(iTime) + 0.0 * vRay.x, 0.0, 0.0, 1.0); }\n");
	gShaders.back().useViewCache = true;
	switchToShader((int)gShaders.size() - 1);
	gElapsed = 0.75; // the first picture differs, so a pixel the redraw missed shows up
	renderMarmaladeSkies(camera);
	gElapsed = 0.25;
	gPairAccumDt[gActivePair] = 1.0;
	memcpy(camera + 0x74, views[1], sizeof(views[1]));
	int strips = 0;
	do {
		renderAfter(camera, 0.001);
		gElapsed += 0.1;
		++strips;
	} while (view.drawing && strips < 100);
	require(strips > 1, "the timed redraw was not spread over frames");
	std::vector<unsigned char> cache(view.width * view.height * 4);
	glfn.glBindFramebuffer(GL_FRAMEBUFFER, view.fbo[view.front]);
	glReadPixels(0, 0, view.width, view.height, GL_RGBA, GL_UNSIGNED_BYTE, cache.data());
	requireNoGlError("cached view readback");
	for (size_t i = 0; i < cache.size(); i += 4)
		require(abs((int)cache[i] - (int)cache[0]) <= 1, "strips of one redraw used different times");
	require(abs((int)cache[0] - 64) <= 2, "the redraw did not use its starting time");

	// A steady turn of 600 degrees a second must stay inside the shown view on every frame, although each picture is
	// shown only after it has been drawn, and SkyRate asks for only 10 a second.
	for (int fps : { 480, 1380 }) {
		float worst = 0.0f;
		float yaw = 0.0f;
		for (int f = 0; f < fps / 4; ++f) {
			yaw += 10.4720f / (float)fps;
			const float m[9] = { cosf(yaw), sinf(yaw), 0, -sinf(yaw), cosf(yaw), 0, 0, 0, 1 };
			memcpy(camera + 0x74, m, sizeof(m));
			renderAfter(camera, 1.0 / fps);
			float reach[2];
			viewReach(view.shown, m + 3, m, m + 6, reach);
			if (f < fps / 15) continue;
			worst = (std::max)(worst, reach[0]);
			if (reach[0] > 1.0f || reach[1] > 1.0f) {
				fprintf(stderr, "GL smoke: turn left the shown view at frame %d (%d FPS): reach %.3f\n", f, fps, reach[0]);
				exit(1);
			}
		}
		printf("Steady turn at %d FPS: worst reach %.3f\n", fps, worst);
	}

	const float identity[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };
	memcpy(camera + 0x74, identity, sizeof(identity));
	glfn.glBindFramebuffer(GL_FRAMEBUFFER, 0);
	glfn.glDeleteFramebuffers(1, &target);
	glDeleteTextures(1, &color);
	gSkyRate = 0;
	printf("Sky view cache direction, quality, reprojection and rate limit passed.\n");
}

// Slow clouds (the "rate" tag): few redraws while the view holds still, never an uncovered edge while it turns, a
// fresh picture once it stops; a sky too slow for the GPU must not feed its own slowdown; and the noise texture.
static void checkSlowSky(char* camera) {
	const int cloud = findShaderIndex("stock_aliengreysky");
	require(cloud >= 0 && gShaders[cloud].viewRate == 40 && gShaders[cloud].useViewCache, "the rate tag is parsed");
	require(!glfn.hasNoise || gShaders[cloud].locNoise >= 0, "the cloud sky does not use the noise texture");

	GLuint target = 0, color = 0;
	glGenTextures(1, &color);
	glBindTexture(GL_TEXTURE_2D, color);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 256, 256, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
	glfn.glGenFramebuffers(1, &target);
	glfn.glBindFramebuffer(GL_FRAMEBUFFER, target);
	glfn.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, color, 0);
	glViewport(0, 0, 256, 256);

	resetPrefsToDefaults();
	gFadeSec = 0.0f;
	gSpeed = 0.25f;
	if (glfn.hasNoise) {
		// The texture must hold the shaders' own hash, or the clouds change shape.
		addFixtureShader("test_noise",
			"#version 120\n"
			"varying vec3 vRay; uniform sampler3D uNoise;\n"
			"float hash3(vec3 c) {\n"
			"    vec3 p = fract(c * vec3(0.1031, 0.1030, 0.0973));\n"
			"    p += dot(p, p.yxz + 33.33);\n"
			"    return fract((p.x + p.y) * p.z);\n"
			"}\n"
			"void main() {\n"
			"    vec3 c = vec3(mod(floor(gl_FragCoord.xy), 128.0), floor(gl_FragCoord.x / 128.0) * 77.0 + floor(gl_FragCoord.y / 128.0) * 31.0);\n"
			"    float off = length(texture3D(uNoise, (c + 0.5) / 128.0) - vec4(hash3(c), hash3(mod(c + vec3(1.0, 0.0, 0.0), 128.0)),\n"
			"        hash3(mod(c + vec3(0.0, 1.0, 0.0), 128.0)), hash3(mod(c + vec3(1.0, 1.0, 0.0), 128.0))));\n"
			"    gl_FragColor = vec4(off < 0.0001 ? 0.0 : 1.0, 1.0 + 0.0 * vRay.x, 0.0, 1.0);\n"
			"}\n");
		switchToShader((int)gShaders.size() - 1);
		GLint before = 0;
		glfn.glActiveTexture(GL_TEXTURE0 + NOISE_UNIT);
		glBindTexture(GL_TEXTURE_3D, 0x7777);
		glfn.glActiveTexture(GL_TEXTURE0);
		gNoiseBaked = false;
		renderMarmaladeSkies(camera);
		glfn.glActiveTexture(GL_TEXTURE0 + NOISE_UNIT);
		glGetIntegerv(GL_TEXTURE_BINDING_3D, &before);
		glBindTexture(GL_TEXTURE_3D, 0);
		glfn.glActiveTexture(GL_TEXTURE0);
		require(before == 0x7777, "the noise texture's unit was not restored");
		std::vector<unsigned char> px(256 * 256 * 4);
		glReadPixels(0, 0, 256, 256, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
		requireNoGlError("noise texture");
		for (size_t i = 0; i < px.size(); i += 4) require(px[i] == 0 && px[i + 1] == 255, "the noise texture differs from the hash");
	}

	addFixtureShader("test_slow", "#version 120\nvarying vec3 vRay;\nvoid main() { gl_FragColor = vec4(normalize(vRay) * 0.5 + 0.5, 1.0); }\n");
	const int slow = (int)gShaders.size() - 1;
	gShaders[slow].useViewCache = true;
	gShaders[slow].viewRate = 40;
	switchToShader(slow);
	const SkyView& v = gSkyView[gActivePair];
	const int& drawn = gPairFrame[gActivePair];
	float yaw = 0.0f;
	float& fov = *(float*)(camera + 0x158);
	const float fov90 = fov;
	auto frame = [&](float dt, float degPerSec) { // one game frame of dt seconds
		yaw += degPerSec * 0.0174532925f * dt;
		const float c = cosf(yaw), s = sinf(yaw), m[9] = { c, s, 0, -s, c, 0, 0, 0, 1 };
		memcpy(camera + 0x74, m, sizeof(m));
		renderAfter(camera, dt);
		float reach[2], right[3];
		for (int i = 0; i < 3; ++i) right[i] = m[i] * fov / fov90;
		viewReach(v.shown, m + 3, right, m + 6, reach);
		return (std::max)(reach[0], reach[1]);
	};
	auto redraws = [&](float dt, float degPerSec) { // in one second, after settling
		for (int i = 0; i < 60; ++i) frame(dt, degPerSec);
		const int before = drawn;
		for (int i = 0; i < (int)(1.0f / dt); ++i) frame(dt, degPerSec);
		return drawn - before;
	};
	const float dt = 1.0f / 280.0f;
	const int still = redraws(dt, 0.0f);
	const float restWide = v.shown.scale[0]; // a still view's picture has exactly the screen's resolution
	const int turning = redraws(dt, 120.0f);
	gShaders[slow].viewRate = 0;
	const int untagged = redraws(dt, 0.0f);
	gShaders[slow].viewRate = 10;
	const int stillest = redraws(dt, 0.0f), creeping = redraws(dt, 20.0f);
	const float creepingWide = v.shown.scale[0];
	gShaders[slow].viewRate = 40;
	printf("Slow sky at Speed 0.25: %d redraws a second still, %d turning; without the tag %d; tagged 10: %d still, %d turning slowly, %.2f as wide.\n",
		still, turning, untagged, stillest, creeping, creepingWide);
	require(still >= 8 && still <= 11, "a still view of slow clouds redraws at the wrong rate");
	require(stillest >= 3 && stillest <= 5, "a still view of the slowest clouds redraws at the wrong rate");
	require(creeping >= 8 && creepingWide < 1.16f, "a slow turn makes the slowest skies blurry");
	require(turning > still && turning <= 41, "turning redraws slow clouds more often than the tag allows");
	require(untagged >= 50, "a sky without the tag lost its update rate");

	fov = fov90 * 1.732f; // 120 degrees
	const struct { float fps; bool shapes; } screens[] = { { 280.0f, false }, { 60.0f, false }, { 280.0f, true }, { 60.0f, true }, { 30.0f, true } };
	for (const auto& screen : screens) {
		const float fps = screen.fps;
		if (screen.shapes && glfn.hasShapes) { // most cloud skies draw a shape map before the picture, and it is part of the redraw
			gShaders[slow].shapes = gShaders[cloud].shapes;
			gShaders[slow].shapeLayers = gShaders[cloud].shapeLayers;
		}
		for (float speed : { 20.0f, 120.0f, 400.0f, 600.0f }) {
			for (int i = 0; i < (int)(fps * 0.4f); ++i) frame(1.0f / fps, speed);
			float worst = 0.0f, wide = 0.0f;
			const int before = drawn;
			for (int i = 0; i < (int)fps; ++i) {
				worst = (std::max)(worst, frame(1.0f / fps, speed));
				wide = (std::max)(wide, v.shown.scale[0]);
			}
			const int count = drawn - before;
			require(count <= 61, "a fast turn redraws more than 60 times a second");
			int wait = 0; // until a picture for the exact view, at full resolution, is up: the longest of turns that end at any point of a redraw
			for (int turn = 0; turn < 40; ++turn) {
				for (int i = 0; turn && i < 24 + turn; ++i) frame(1.0f / fps, speed);
				int held = 0;
				do { frame(1.0f / fps, 0.0f); ++held; } while (held < 100 && (v.drawing || v.shown.scale[0] > restWide || memcmp(v.drawn, v.seen, sizeof(v.drawn))));
				wait = (std::max)(wait, held);
			}
			printf("Slow sky%s turning %.0f deg/s at %.0f FPS: %d redraws, worst reach %.3f, %.2f as wide, sharp %.0f ms after stopping at most\n",
				gShaders[slow].shapeLayers ? " with a shape map" : "", speed, fps, count, worst, wide, 1000.0f * (float)wait / fps);
			require(worst <= 1.0f, "a turn uncovered the edge of a slow sky");
			require(speed != 400.0f || wide < 1.85f, "a turning view's picture is wider, so blurrier, than it needs to be");
			require((float)wait / fps < 0.07f, "no sharp picture soon after the turn stopped");
		}
	}

	gShaders[slow].shapes = {};
	gShaders[slow].shapeLayers = 0;
	fov = fov90;

	// A sky's cost must be its own: the previous sky's last reading is still on its way when a new one starts.
	if (glfn.hasTimer) {
		for (int i = 0; i < 20 || v.timed <= 0.0f; ++i) frame(1.0f / 280.0f, 120.0f);
		switchToShader(cloud);
		glFinish();
		frame(1.0f / 280.0f, 120.0f);
		require(gSkyView[gActivePair].stripSec == 0.0f, "a new sky is judged by the previous one's cost");
		glFinish();
		for (int i = 0; i < 100 && !(v.stripSec > 0.0f); ++i) { frame(1.0f / 280.0f, 120.0f); glFinish(); }
		require(v.stripSec > 0.0f, "the strip cost is never measured");
		switchToShader(slow);
	}

	// A turn that starts while a redraw is taking its time does not wait for it.
	for (int i = 0; i < 300 && !(v.drawing && !v.urgent && v.strip > 0); ++i) frame(dt, 0.0f);
	require(v.drawing && !v.urgent, "a still view's redraw is not spread out");
	int late = 0;
	for (int i = 1; i <= 100; ++i)
		if (frame(dt, 400.0f) > 1.0f) late = i;
	printf("Slow sky covers the view %.0f ms after a sudden fast turn starts\n", 1000.0f * dt * (float)late);
	require(dt * (float)late < 0.05f, "a sudden turn waits for a redraw that was taking its time");

	// The strip budget: frames of 10 ms, and a sky of 135 ms a redraw with a shape map, due 60 times a second. Without a
	// measurement it draws all it is owed, however long that makes the frame.
	for (float fine : { 1.0f, 0.25f }) {
		for (float cost : { 0.0f, 0.135f }) {
			SkyView model = {};
			model.stripSec = cost / (float)VIEW_STRIPS;
			model.fine = fine;
			model.layers = 3;
			float sky = 0.0f, worst = 0.0f;
			for (int i = 0; i < 400; ++i) {
				if (model.strip == VIEW_STRIPS || !i) { model.strip = VIEW_STRIPS - allStrips(model, fine); model.owed = 0.0f; }
				const int strips = stripsNow(model, 0.010f + sky, 60.0f);
				const float work = stripWork(model, strips);
				model.strip += strips;
				model.lastSec = work * model.stripSec;
				sky = work * 0.135f / (float)VIEW_STRIPS;
				worst = (std::max)(worst, sky);
			}
			if (cost > 0.0f) require(worst <= 0.0051f, "a slow sky takes more than half as long as the rest of the frame");
			else require(worst > 0.03f, "the strip model no longer shows the slowdown it guards against");
		}
	}
	// The aim of a picture counts on the frames its redraw takes, so it must not take one more.
	for (int layers : { 0, 2, 3 }) for (float fine : { 1.0f, 0.4f, 0.25f }) for (float cost : { 0.0f, 0.002f, 0.02f, 0.135f })
		for (float fps : { 10.0f, 30.0f, 60.0f, 144.0f, 280.0f }) for (bool urgent : { false, true }) {
			SkyView model = {};
			model.stripSec = cost / (float)VIEW_STRIPS;
			model.fine = fine;
			model.layers = layers;
			model.urgent = urgent;
			model.strip = VIEW_STRIPS - allStrips(model, fine);
			int most, took = 0;
			const int expected = redrawFrames(model, 1.0f / fps, 40.0f, urgent, fine, most);
			for (; model.strip < VIEW_STRIPS && took < 1000; ++took) model.strip += stripsNow(model, 1.0f / fps, 40.0f);
			if (took != expected) fprintf(stderr, "GL smoke: %d layers, fine %.2f, %.0f ms, %.0f FPS%s: %d frames, not %d\n",
				layers, fine, 1000.0f * cost, fps, urgent ? ", urgent" : "", took, expected);
			require(took == expected, "a redraw does not take the frames its picture was aimed for");
		}
	SkyView capped = {}; // 60 FPS with time to spare still finishes a redraw at once
	capped.stripSec = 0.008f / (float)VIEW_STRIPS;
	capped.fine = 1.0f;
	require(stripsNow(capped, 1.0f / 60.0f, 60.0f) == VIEW_STRIPS, "a fast GPU at a low frame rate must keep up");
	SkyView even = {}; // 3 ms, ten times a second at 280 FPS: a little on many frames
	even.stripSec = 0.003f / (float)VIEW_STRIPS;
	even.fine = 1.0f;
	int frames = 0, most = 0;
	for (; even.strip < VIEW_STRIPS && frames < 100; ++frames) {
		const int strips = stripsNow(even, dt, 10.0f);
		even.strip += strips;
		most = (std::max)(most, strips);
	}
	require(frames > 20 && frames <= 28 && most <= VIEW_STRIPS / 8, "a redraw is not spread evenly over its interval");

	// A graphics card that needs 135 ms a redraw draws fewer pixels while the view turns, and all of them once it stops.
	const bool hadTimer = glfn.hasTimer;
	glfn.hasTimer = false; // keeps the cost set here
	float slowSec = 0.0f;
	auto slowFrame = [&](float degPerSec) {
		gSkyView[gActivePair].stripSec = slowSec / (float)VIEW_STRIPS;
		return frame(1.0f / 70.0f, degPerSec);
	};
	// It draws few enough for the picture to be up in 30 ms, three of these frames, whatever it needs for a whole one.
	for (slowSec = 0.014f; slowSec < 0.045f; slowSec += 0.001f) {
		for (int i = 0, unfinished = 0; i < 60; ++i) {
			slowFrame(60.0f);
			unfinished = v.drawing ? unfinished + 1 : 0;
			if (unfinished > 2 && i > 20) fprintf(stderr, "GL smoke: a card that needs %.0f ms\n", 1000.0f * slowSec);
			require(unfinished <= 2 || i <= 20, "a turning view's picture is late on a slow GPU");
		}
	}
	slowSec = 0.135f;
	auto pixel = [&](int x, int y, unsigned char px[4]) {
		glReadPixels(x, y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
	};
	int checked = 0;
	for (int i = 0; i < 70; ++i) {
		if (slowFrame(60.0f) > 1.0f || v.shown.width == v.width) continue;
		const float s = 8.5f / 128.0f - 1.0f, c = cosf(yaw), n = sinf(yaw), d[3] = { -n + s * c, c + s * n, s };
		unsigned char px[4];
		pixel(8, 8, px);
		for (int k = 0; k < 3; ++k)
			require(fabsf((float)px[k] - 127.5f - 127.5f * d[k] / sqrtf(dot3(d, d))) < 4.0f, "a picture with fewer pixels points the wrong way");
		++checked;
	}
	printf("Slow GPU: %d of 70 frames of a turn showed fewer pixels, %dx%d of %dx%d\n", checked, v.shown.width, v.shown.height, v.width, v.height);
	require(checked > 40 && v.shown.width >= v.width / 2 && v.shown.height >= v.height / 2, "a slow GPU draws every pixel of a turning view");
	for (int i = 0; i < 140; ++i) slowFrame(0.0f);
	require(v.shown.width == v.width && v.shown.height == v.height, "a view standing still is not at full resolution");

	// Beyond such a picture its edge repeats, not what an older, larger one left in the rest of the texture.
	switchToShader(findShaderIndex("test_view_time"));
	gElapsed = 0.75;
	for (int i = 0; i < 140; ++i) { gElapsed = 0.75; slowFrame(0.0f); }
	for (int i = 0; i < 70; ++i) { gElapsed = 0.25; slowFrame(60.0f); }
	require(gSkyView[gActivePair].shown.width < gSkyView[gActivePair].width, "a slow GPU draws every pixel of a turning view");
	require(slowFrame(70.0f * 90.0f) > 1.0f, "the test turn does not leave the picture");
	for (int x : { 0, 128, 255 }) {
		unsigned char px[4];
		pixel(x, 128, px);
		require(abs((int)px[0] - 64) <= 2, "an older picture shows beside one with fewer pixels");
	}
	glfn.hasTimer = hadTimer;

	const float identity[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };
	memcpy(camera + 0x74, identity, sizeof(identity));
	glfn.glBindFramebuffer(GL_FRAMEBUFFER, 0);
	glfn.glDeleteFramebuffers(1, &target);
	glDeleteTextures(1, &color);
	requireNoGlError("slow sky");
	resetPrefsToDefaults();
	gFadeSec = 0.0f;
	gSkyRate = 0;
}

// The shape map: a sky that names MARMALADE_SHAPES must read from it what its own function gives, in every strip of a
// redraw, through a crossfade to another such sky, and without the view cache.
static void checkShapeMap(char* camera) {
	const std::string dir = "Release\\test_shapes";
	CreateDirectoryA(dir.c_str(), NULL);
	const int first = (int)gShaders.size();
	for (int layers : { 1, 3 }) {
		const std::string path = dir + "\\test_shapes" + (layers == 1 ? "1" : "2") + ".frag";
		FILE* f = NULL;
		require(fopen_s(&f, path.c_str(), "wb") == 0 && f, "could not write a shape map fixture");
		fprintf(f, "#version 120\n%s\nvarying vec3 vRay; uniform float iTime, uAlpha;\n"
			"#ifndef MARMALADE_SHAPES\n#define shapeMap shapes\n#endif\n"
			"vec4 shapes(vec2 p, float layer) { return vec4(sin(p * 0.3 + iTime * %d.0 + layer), sin((p.x - p.y) * 0.2) * 3.0, 3.0 - layer); }\n"
			"void main() {\n"
			"    vec2 p = vRay.xy / max(abs(vRay.z), 0.05 * length(vRay));\n"
			"    vec4 off = vec4(0.0);\n"
			"    for (int i = 0; i < %d; i++) off = max(off, abs(shapeMap(p, float(i)) - shapes(p, float(i))));\n"
			"    gl_FragColor = vec4(max(max(off.x, off.y), max(off.z, off.w)) < %s ? 0.0 : 1.0, 1.0, 0.0, uAlpha);\n"
			"}\n", layers == 1 ? "" : "// MarmaladeSkies shapes 3", layers, layers,
			layers == 1 ? "0.003" : "0.02"); // the view turns for this one, past the map's corners, where it is coarser
		fclose(f);
	}
	scanShaderDir(dir.c_str(), "");
	for (const char* n : { "\\test_shapes1.frag", "\\test_shapes2.frag" }) DeleteFileA((dir + n).c_str());
	RemoveDirectoryA(dir.c_str());
	require((int)gShaders.size() == first + 2, "the shape map fixtures did not load");
	for (int i = first; i < first + 2; ++i)
		require(gShaders[i].useViewCache && (gShaders[i].shapes.program != 0) == glfn.hasShapes, "a sky's shape map was not compiled");

	GLuint target = 0, color = 0;
	glGenTextures(1, &color);
	glBindTexture(GL_TEXTURE_2D, color);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 256, 256, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
	glfn.glGenFramebuffers(1, &target);
	glfn.glBindFramebuffer(GL_FRAMEBUFFER, target);
	glfn.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, color, 0);
	glViewport(0, 0, 256, 256);
	glfn.glActiveTexture(GL_TEXTURE0 + SHAPES_UNIT);
	glBindTexture(GL_TEXTURE_2D, 0x7778);
	glfn.glActiveTexture(GL_TEXTURE0);

	resetPrefsToDefaults();
	std::vector<unsigned char> px(256 * 256 * 4);
	auto frames = [&](int count, const char* what, float slowSec = 0.0f) { // the time runs on while a redraw is spread over them
		for (int i = 0; i < count; ++i) {
			gElapsed += 0.3;
			if (slowSec > 0.0f) { // the view turns, on a graphics card that needs this long a redraw
				const float c = cosf(0.01f * (float)i), s = sinf(0.01f * (float)i), m[9] = { c, s, 0, -s, c, 0, 0, 0, 1 };
				memcpy(camera + 0x74, m, sizeof(m));
				gSkyView[gActivePair].stripSec = slowSec / (float)VIEW_STRIPS;
			}
			glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
			glClear(GL_COLOR_BUFFER_BIT);
			renderAfter(camera, 1.0 / 250.0);
			glReadPixels(0, 0, 256, 256, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
			requireNoGlError(what);
			for (size_t p = 0; p < px.size(); p += 4) {
				require(px[p + 1] >= 254, "a sky with a shape map does not cover the screen");
				if (px[p]) fprintf(stderr, "GL smoke: %s, frame %d, pixel %d %d\n", what, i, (int)(p / 4 % 256), (int)(p / 1024));
				require(px[p] == 0, "the shape map differs from the sky's own function");
			}
		}
	};
	gFadeSec = 0.0f;
	switchToShader(first);
	frames(30, "shape map, redraws spread over frames");
	require(gPairFrame[gActivePair] > 1, "the shape map check saw no second redraw");
	gFadeSec = 0.1f;
	switchToShader(first + 1);
	frames(12, "shape maps, crossfade");
	require(gFadeT < 1.0f, "the shape map check ran past the crossfade");
	gFadeSec = 0.0f;
	switchToShader(0);
	renderMarmaladeSkies(camera);
	switchToShader(first + 1);
	const bool hadTimer = glfn.hasTimer;
	glfn.hasTimer = false; // keeps the cost set here
	for (int parts : { 3, 4 }) { // a picture with fewer pixels comes with a map that is drawn in smaller parts
		frames(90, "shape map, layers in parts", parts == 3 ? 0.025f : 0.135f);
		require(!glfn.hasShapes || layerParts(gSkyView[gActivePair].fine) == parts, "the shape map check did not draw the layers in parts");
	}
	glfn.hasTimer = hadTimer;
	const float ahead[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };
	memcpy(camera + 0x74, ahead, sizeof(ahead));
	switchToShader(0); // so the first sky comes back on the other one's map, which has more layers
	renderMarmaladeSkies(camera);
	switchToShader(first);
	frames(3, "shape map, another sky's before it");
	gSkyRate = 0;
	frames(2, "shape map, no view cache");

	GLint bound = 0;
	glfn.glActiveTexture(GL_TEXTURE0 + SHAPES_UNIT);
	glGetIntegerv(GL_TEXTURE_BINDING_2D, &bound);
	glBindTexture(GL_TEXTURE_2D, 0);
	glfn.glActiveTexture(GL_TEXTURE0);
	require(bound == 0x7778, "the shape map's unit was not restored");
	glfn.glBindFramebuffer(GL_FRAMEBUFFER, 0);
	glfn.glDeleteFramebuffers(1, &target);
	glDeleteTextures(1, &color);
	requireNoGlError("shape map");
	resetPrefsToDefaults();
	gFadeSec = 0.0f;
	gSkyRate = 0;
	printf("Shape maps match the skies' own functions.\n");
}

// The stock sky as the game draws it: a textured dome above a sky detail of 0.33, else a cleared screen.
static int gDomes = 0;
static void __fastcall stockSky(void*, void*, void*) { if (*gStockSkyDetail > 0.33f) ++gDomes; }

// No work that nobody sees or hears: the stock sky under one of ours that fills the screen, and the music without a sky
// that uses it or between that sky's redraws.
static void checkNothingWasted(char* camera) {
	static char sky[0x200], surface[0x100];
	static void* table[0x144 / 4 + 1];
	void** const vtable = table;
	table[0x144 / 4] = SET_DEPTH_MODE;
	memcpy(surface, &vtable, sizeof(vtable));
	void* rc[2] = { surface, camera };
	float detail = 1.0f;
	float* const detailWas = gStockSkyDetail;
	gStockSkyDetail = &detail;
	gOrigSkyRender = (void*)stockSky;
	resetPrefsToDefaults();
	gMapHazeOnly = true; // writing a sky's own fog colour back would call the game
	gFadeSec = 0.0f;
	gGain = 0.0f; // whatever this PC is playing
	gCovered = false;
	auto domes = [&](int frames) {
		gDomes = 0;
		for (int i = 0; i < frames; ++i) {
			QueryPerformanceCounter(&gLastTime);
			gLastTime.QuadPart -= gFreq.QuadPart / 250;
			hookSkyRender(sky + 0xa0, NULL, rc);
			require(detail == 1.0f, "the player's sky detail was not put back");
		}
		return gDomes;
	};
	const int cloud = findShaderIndex("stock_greysky"), storm = findShaderIndex("05_electric_storm");
	require(cloud >= 0 && storm >= 0, "could not find the skies to waste nothing on");
	switchToShader(cloud);
	require(domes(1) == 1 && domes(20) == 0, "the stock sky is drawn only until ours covers it");
	require(!gListening && gMusicDt == 0.0, "a sky without music listens to it");
	gAlpha = 0.5f;
	require(domes(3) == 3, "the stock sky is missing behind a see-through one");
	gAlpha = 1.0f;
	gBlendMode = 1;
	require(domes(3) == 3, "the stock sky is missing behind an added one");
	gBlendMode = 0;
	gSkyRate = 0;
	domes(1);
	require(domes(3) == 3, "the stock sky is missing behind one drawn straight to the screen, which may leave gaps");
	gSkyRate = 60;
	domes(1);
	gMapStock = true;
	require(domes(3) == 3, "the map's own sky is missing");
	gMapStock = false;
	domes(1);
	setEnabledState(false);
	require(domes(3) == 3, "the stock sky is missing once disabled");
	setEnabledState(true);

	switchToShader(storm);
	domes(10);
	require(gListening, "a music sky does not listen");
	const SkyView& view = gSkyView[gActivePair];
	const double from = view.elapsed;
	const float clock = view.snap.bassTime;
	int heard = 0;
	for (int i = 0; i < 125; ++i) {
		domes(1);
		heard += gMusicDt == 0.0;
	}
	const double ran = view.elapsed - from;
	require(ran > 0.4 && fabs(view.snap.bassTime - clock - 0.28 * ran) < 1e-3, "the music's clock loses time between redraws");
	require(heard > 20 && heard < 40, "the music is not worked out once a redraw");
	switchToShader(cloud);
	domes(1);
	require(!gListening, "a sky without music goes on listening");
	requireNoGlError("nothing wasted");
	gStockSkyDetail = detailWas;
	gOrigSkyRender = NULL;
	resetPrefsToDefaults();
	printf("No stock sky under ours, and the music worked out on %d of 125 frames.\n", heard);
}

// The live horizon colour: follows a change smoothly, never measures its own fog, hides a beat, respects SetHaze and
// carries on through a crossfade.
static void checkLiveHaze(char* camera) {
	const int bundled = findShaderIndex("01_fractal_cathedral");
	require(bundled >= 0 && gShaders[bundled].liveHaze && gShaders[bundled].useViewCache, "01's live haze tag is parsed");

	// A flat sky with the usual fog: blue, orange from 100 s, and from 1000 s flashing white 2.2 times a second,
	// fading like uBeat.
	addFixtureShader("test_live_haze",
		"#version 120\n"
		"varying vec3 vRay; uniform float uAlpha, iTime, uHorizonBlend; uniform vec3 uHazeColor;\n"
		"void main() {\n"
		"    vec3 c = iTime < 100.0 ? vec3(0.2, 0.4, 0.8) : vec3(0.9, 0.3, 0.1);\n"
		"    if (iTime > 1000.0) c = vec3(exp(-fract(iTime * 2.2) / 2.2 * 5.2));\n"
		"    float fog = exp(-max(normalize(vRay).z, 0.0) * 6.5) * uHorizonBlend;\n"
		"    gl_FragColor = vec4(mix(c, uHazeColor, clamp(fog, 0.0, 1.0)), uAlpha);\n"
		"}\n");
	const int live = (int)gShaders.size() - 1;
	ShaderEntry& sh = gShaders[live];
	sh.useViewCache = sh.hasHaze = sh.liveHaze = true;
	const float tag[3] = { 0.0f, 1.0f, 0.0f }, blue[3] = { 0.2f, 0.4f, 0.8f }, orange[3] = { 0.9f, 0.3f, 0.1f };
	memcpy(sh.haze, tag, sizeof(tag));
	gMapHaze[0] = gMapHaze[1] = gMapHaze[2] = 0.5f;
	gHorizonBlend = 1.0f; // all fog at the horizon: a measurement that saw the fog would only find the tag again
	gSpeed = 0.0f;        // the test sets iTime
	gFadeSec = 0.0f;
	gFadeT = 1.0f;
	gPrevShader = -1;
	switchToShader(live);

	// The state the measurement touches, as another plugin might leave it.
	GLuint otherBuffer = 0;
	glfn.glGenBuffers(1, &otherBuffer);
	glfn.glBindBuffer(GL_PIXEL_PACK_BUFFER, otherBuffer);
	glPixelStorei(GL_PACK_ALIGNMENT, 2);
	glPixelStorei(GL_PACK_ROW_LENGTH, 77);

	float h[3], last[3], biggest = 0.0f;
	auto near3 = [](const float a[3], const float b[3], float tol) {
		return fabsf(a[0] - b[0]) < tol && fabsf(a[1] - b[1]) < tol && fabsf(a[2] - b[2]) < tol;
	};
	auto frames = [&](int n, int fps = 20) {
		for (int i = 0; i < n; ++i) {
			activeHazeColor(last);
			renderAfter(camera, 1.0 / fps);
			activeHazeColor(h);
			for (int c = 0; c < 3; ++c) biggest = (std::max)(biggest, fabsf(h[c] - last[c]));
		}
	};
	gElapsed = 10.0;
	require(activeHazeColor(h) && near3(h, tag, 1e-5f), "a live sky starts from its tag");
	frames(1);
	require(near3(h, tag, 1e-5f), "the first frame still shows the tag's colour");
	frames(200);
	if (!near3(h, blue, 0.01f)) fprintf(stderr, "live haze %.3f %.3f %.3f\n", h[0], h[1], h[2]);
	require(near3(h, blue, 0.01f), "the fog reaches the sky's own colour and does not measure itself");
	requireNoGlError("live haze");
	GLint buffer = 0, align = 0, row = 0;
	glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &buffer);
	glGetIntegerv(GL_PACK_ALIGNMENT, &align);
	glGetIntegerv(GL_PACK_ROW_LENGTH, &row);
	require((GLuint)buffer == otherBuffer && align == 2 && row == 77, "live haze restores the pixel pack state");
	glfn.glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
	glPixelStorei(GL_PACK_ALIGNMENT, 4);
	glPixelStorei(GL_PACK_ROW_LENGTH, 0);

	gElapsed = 200.0; // the sky changes in one frame
	biggest = 0.0f;
	frames(10);
	require(h[0] > 0.21f && h[0] < 0.5f, "the fog is on its way half a second after the sky changed");
	frames(200);
	require(near3(h, orange, 0.01f), "the fog reaches the changed sky's colour");
	require(biggest < 0.045f, "the fog jumped with the sky"); // LIVE_HAZE_TAU gives 0.037
	const float drift = biggest;

	float low = 1.0f, high = 0.0f;
	for (int i = 0; i < 2000; ++i) {
		gElapsed = 1000.001 + i * 0.01;
		frames(1, 100);
		if (i >= 1000) { low = (std::min)(low, h[0]); high = (std::max)(high, h[0]); }
	}
	// LIVE_HAZE_TAU leaves 0.088 of a whole black-to-white flash; no sky flashes nearly that hard.
	require(high - low < 0.10f, "a black-to-white beat shows in the fog");

	gElapsed = 200.0;
	frames(200);
	const char* rgb[] = { "SetHaze", "10", "20", "30" };
	const char* mapArg[] = { "SetHaze", "map" };
	cmdSetHaze(NULL, 0, 4, rgb);
	frames(3);
	require(activeHazeColor(h) && fabsf(h[2] - 30.0f / 255.0f) < 1e-4f, "SetHaze(r, g, b) beats the live colour");
	cmdSetHaze(NULL, 0, 2, mapArg);
	frames(3);
	require(!activeHazeColor(h) && h[0] == 0.5f, "SetHaze(map) beats the live colour");
	cmdResetHaze(NULL, 0, 1, NULL);
	require(activeHazeColor(h) && near3(h, orange, 0.01f), "ResetHaze returns to the live colour");

	gFadeSec = 2.0f;
	switchToShader(findShaderIndex("stock_litesky"));
	require(activeHazeColor(h) && near3(h, orange, 0.01f), "a crossfade starts from the outgoing sky's live colour");
	biggest = 0.0f;
	frames(45);
	const float lite[3] = { 192.0f / 255.0f, 214.0f / 255.0f, 212.0f / 255.0f };
	require(near3(h, lite, 1e-4f) && biggest < 0.03f, "the fog fades from the live colour to the next sky's tag");
	switchToShader(live);
	require(activeHazeColor(h) && near3(h, lite, 1e-4f), "a crossfade to a live sky starts from the outgoing colour");
	biggest = 0.0f;
	frames(200);
	require(near3(h, orange, 0.01f) && biggest < 0.05f, "a crossfade ends at the live colour without a jump");
	requireNoGlError("live haze crossfade");

	// A flat sky is measured from its image on the dome: without its fog, and not added up in the additive blend mode.
	addFixtureShader("test_live_flat", "#version 120\nvoid main() { gl_FragColor = vec4(0.6, 0.2, 0.4, 1.0); }\n");
	const int flat = (int)gShaders.size() - 1;
	gShaders[flat].project2D = gShaders[flat].hasHaze = gShaders[flat].liveHaze = true;
	memcpy(gShaders[flat].haze, tag, sizeof(tag));
	gFadeSec = 0.0f;
	gBlendMode = 1;
	switchToShader(flat);
	frames(200);
	const float own[3] = { 0.6f, 0.2f, 0.4f };
	require(near3(h, own, 0.01f), "the fog reaches a flat sky's own colour");
	require(gBlendMode == 1 && gHorizonBlend == 1.0f, "measuring leaves the blend settings alone");
	// 50 ms a frame measures on every third one, so three frames cover it.
	const GLenum state[] = { GL_VIEWPORT, GL_CURRENT_PROGRAM, GL_ACTIVE_TEXTURE, GL_TEXTURE_BINDING_2D, GL_BLEND, 0x8CA6 /* framebuffer */ };
	GLint was[6][4] = {}, now[6][4] = {};
	glEnable(GL_BLEND);
	for (int i = 0; i < 6; ++i) glGetIntegerv(state[i], was[i]);
	const unsigned asked = gLiveHaze[gActivePair].askedAt;
	frames(3);
	for (int i = 0; i < 6; ++i) glGetIntegerv(state[i], now[i]);
	require(gLiveHaze[gActivePair].askedAt != asked && memcmp(was, now, sizeof(was)) == 0, "measuring restores the OpenGL state");
	requireNoGlError("live haze of a flat sky");
	printf("Live haze: biggest 50 ms step %.4f after a sudden change, beat ripple %.4f, no self-measurement.\n", drift, high - low);
	resetPrefsToDefaults();
	gFadeT = 1.0f;
	gPrevShader = -1;
}

// The engine's set of lights as syncPlanetLighting reads it, and the manager that hands it out.
static char gTestLights[0x80];
static void* __fastcall testManager(void*, void*, int) { return gTestLights; }

int main(int argc, char** argv) {
	float parsed = 0;
	require(!parseFiniteFloat("NaN", parsed) && !parseFiniteFloat("inf", parsed) &&
		!parseFiniteFloat("1e45", parsed) && !parseFiniteFloat("3xxx", parsed) &&
		parseFiniteFloat(" 0.75 ", parsed) && parsed == 0.75f, "console numeric guard");
	for (int i = -1; i <= 3; ++i) require(!validGLProc((PROC)i), "WGL invalid sentinel");
	checkEvenPace();
	void** slot = (void**)VirtualAlloc(NULL, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
	require(slot != NULL, "test slot allocation");
	*slot = (void*)1;
	DWORD old;
	require(VirtualProtect(slot, 4096, PAGE_READONLY, &old), "test slot protection");
	void* predecessor = NULL;
	require(installHook(slot, (void*)2, predecessor) == HookInstalled &&
		predecessor == (void*)1 && *slot == (void*)2, "chain predecessor");
	require(installHook(slot, (void*)2, predecessor) == HookFailed &&
		predecessor == (void*)1, "duplicate installation");
	MEMORY_BASIC_INFORMATION info;
	require(VirtualQuery(slot, &info, sizeof(info)) && info.Protect == PAGE_READONLY, "slot protection restore");
	VirtualFree(slot, 0, MEM_RELEASE);
	require(installHook(NULL, (void*)2, predecessor) == HookFailed, "failed protection change");
	const HINSTANCE instance = GetModuleHandleA(NULL);
	WNDCLASSA windowClass = {};
	windowClass.style = CS_OWNDC;
	windowClass.lpfnWndProc = DefWindowProcA;
	windowClass.hInstance = instance;
	windowClass.lpszClassName = "MarmaladeSkiesGlSmoke";
	require(RegisterClassA(&windowClass) != 0, "could not register hidden window class");
	HWND window = CreateWindowExA(0, windowClass.lpszClassName, "", WS_POPUP,
		0, 0, 32, 32, NULL, NULL, instance, NULL);
	require(window != NULL, "could not create hidden window");
	HDC dc = GetDC(window);
	require(dc != NULL, "could not get window device context");
	PIXELFORMATDESCRIPTOR format = {};
	format.nSize = (WORD)sizeof(format);
	format.nVersion = 1;
	format.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
	format.iPixelType = PFD_TYPE_RGBA;
	format.cColorBits = 24;
	const int formatIndex = ChoosePixelFormat(dc, &format);
	require(formatIndex != 0 && SetPixelFormat(dc, formatIndex, &format), "could not set pixel format");
	HGLRC initial = wglCreateContext(dc);
	HGLRC replacement = wglCreateContext(dc);
	require(initial && replacement && initial != replacement, "could not create two compatibility contexts");

	alignas(float) char camera[0x1ac] = {};
	const float identity[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };
	const float windows[4] = { 1, 1, 0, 0 };
	const float nearPlane = 1.0f;
	memcpy(camera + 0x74, identity, sizeof(identity));
	memcpy(camera + 0x158, windows, sizeof(windows));
	memcpy(camera + 0x1a8, &nearPlane, sizeof(nearPlane));

	gEnabled = false;
	gFadeSec = 0.0f;
	gProjection = 2;
	gSkyRate = 0; // tight-loop frame-counter assertions test uncapped mode first
	require(wglMakeCurrent(dc, initial), "could not activate initial context");
	gLastCtx = initial;
	gReloadPending = true;
	require(!ensureGLReady() && gShaders.empty(), "reload after failed initialization");
	gLastCtx = NULL;
	require(ensureGLReady(), "renderer initialization failed");
	requireLoadedShaders();
	const char* feedbackName = "02_milkdrop_fluid_warp";
	int feedback = -1;
	for (int i = 0; i < (int)gShaders.size(); ++i)
		if (gShaders[i].name == feedbackName) feedback = i;
	require(feedback >= 0 && gShaders[feedback].usesFeedback, "could not find bundled feedback fixture");
	switchToShader(feedback);
	checkFeedback(camera, 2);
	switchToShader(5);
	checkFeedback(camera, 3);
	switchToShader(feedback);
	gReloadPending = true;
	require(ensureGLReady() && !gReloadPending && !gPairFrame[0] && !gPairFrame[1], "reload restart");
	checkFeedback(camera, 1);

	require(wglMakeCurrent(dc, replacement), "could not activate replacement context");
	require(wglDeleteContext(initial), "could not destroy initial context");
	require(ensureGLReady(), "renderer failed to initialize replacement context");
	requireLoadedShaders();
	require(gCurrentShader >= 0 && gCurrentShader < (int)gShaders.size() &&
		gShaders[gCurrentShader].name == feedbackName, "context replacement lost shader selection");
	checkFeedback(camera, 1);
	checkCompositing(camera);

	checkViewCache(camera);
	checkSlowSky(camera);
	checkShapeMap(camera);

	if (argc > 1 || GetFileAttributesA("tests\\toy\\channels.txt") != INVALID_FILE_ATTRIBUTES)
		checkToy(camera, argc > 1 ? argv[1] : NULL, argc > 2 && !strcmp(argv[2], "bake"));

	// Verify MarmaladeSkies.ini persistence & shader query matching
	{
		resetPrefsToDefaults();
		require(gEnabled && fabsf(gHorizonBlend - 0.35f) < 1e-3f, "default prefs are enabled with horizon 0.35");
		require(findShaderIndex("fluid") == feedback, "findShaderIndex matches substring");
		require(findShaderIndex("2") == 1, "findShaderIndex matches 1-based index");
		const char* query[] = { "Get", "name", "2" };
		require(gShaders[1].name == cmdGet(NULL, 0, 3, query), "Get returns a sky's name");
		query[1] = "SkyQuality";
		require(!strcmp(cmdGet(NULL, 0, 2, query), "100"), "Get returns a setting");

		switchToShader(feedback);
		gHorizonBlend = 0.52f;
		gAutoCycleSec = 45.0f;
		gSpeed = 1.4f;
		gCustomHazeOn = true;
		gCustomHaze[0] = 20.0f / 255.0f;
		gCustomHaze[1] = 30.0f / 255.0f;
		gCustomHaze[2] = 60.0f / 255.0f;
		gSkyRate = 30;
		gSkyQuality = 60;
		gHidePlanets = false;
		const std::string iniPath = "Release\\test_marmalade_prefs.ini";
		require(savePrefsToFile(iniPath), "savePrefsToFile failed");

		resetPrefsToDefaults();
		require(gSkyRate == 60 && gSkyQuality == 100 && gHidePlanets, "default perf/planet prefs mismatch");
		require(loadPrefsFromFile(iniPath), "loadPrefsFromFile failed");
		require(gDesiredShaderName == feedbackName && fabsf(gHorizonBlend - 0.52f) < 1e-3f &&
			fabsf(gAutoCycleSec - 45.0f) < 1e-3f && fabsf(gSpeed - 1.4f) < 1e-3f && gCustomHazeOn &&
			gSkyRate == 30 && gSkyQuality == 60 && !gHidePlanets,
			"MarmaladeSkies ini round-trip mismatch");

		std::map<std::string, std::string> nextEntries;
		nextEntries["Shader"] = "starnest";
		nextEntries["Haze"] = "map";
		nextEntries["Projection"] = "cube";
		require(applyPrefEntries(nextEntries), "applyPrefEntries failed");
		require(gDesiredShaderName == "starnest" && !gCustomHazeOn && gProjection == 1 &&
			findShaderIndex(gDesiredShaderName.c_str()) >= 0,
			"MarmaladeSkies ini shader/haze/projection apply mismatch");

		DeleteFileA(iniPath.c_str());
		resetPrefsToDefaults();
	}

	// Follow the map: the Sky's dmlName picks stock_<name>; a hand pick holds until a new Sky
	{
		char skyA[0x100] = {}, skyB[0x100] = {};
		const char* dmlA = "Skies\\LiteSky.dml";
		const char* dmlB = "custom_nohd.dml"; // a map's own sky with no stock_ shader
		*(const char**)(skyA + 0x18) = dmlA; // the hook sees Sky + 0xa0; dmlName is Sky + 0xb8
		*(const char**)(skyB + 0x18) = dmlB;
		const char* on[] = { "FollowMap", "1" };
		cmdFollowMap(NULL, 0, 2, on);
		followMapSky(skyA);
		require(gShaders[gCurrentShader].name == "stock_litesky" && !gMapStock && gMapSkyName == "litesky",
			"follow the map picks stock_litesky for LiteSky.dml");
		switchToShader(feedback);
		followMapSky(skyA);
		require(gCurrentShader == feedback, "a hand pick holds on the same map");
		followMapSky(skyB);
		const char* query[] = { "Get", "mapstock" };
		require(gMapStock && gCurrentShader == feedback && !strcmp(cmdGet(NULL, 0, 2, query), "1"),
			"a map sky without an HD version shows the map's own");
		switchToShader(1);
		require(!gMapStock, "a hand pick replaces the map's own sky");
		followMapSky(skyA);
		require(gShaders[gCurrentShader].name == "stock_litesky", "a new map follows again");

		const std::string iniPath = "Release\\test_marmalade_follow.ini";
		require(savePrefsToFile(iniPath), "savePrefsToFile failed (follow)");
		resetPrefsToDefaults();
		require(!gFollowMap && !gMapStock, "follow the map is off by default");
		require(loadPrefsFromFile(iniPath) && gFollowMap, "FollowMap ini round-trip");
		DeleteFileA(iniPath.c_str());
		resetPrefsToDefaults();
	}

	// Haze: SetHaze's colour, else the sky's own "MarmaladeSkies haze" tag (blended through a crossfade), else the map's
	{
		const int tagged = findShaderIndex("stock_litesky");
		// Its own sky without a tag, so the check holds when every bundled sky has one.
		addFixtureShader("test_no_haze_tag",
			"#version 120\nuniform float uAlpha;\nvoid main() { gl_FragColor = vec4(0.0, 0.0, 0.0, uAlpha); }\n");
		const int plain = (int)gShaders.size() - 1;
		require(tagged >= 0 && !gShaders[plain].hasHaze && gShaders[tagged].hasHaze && !gShaders[tagged].liveHaze &&
			fabsf(gShaders[tagged].haze[0] - 192.0f / 255.0f) < 1e-4f && fabsf(gShaders[tagged].haze[2] - 212.0f / 255.0f) < 1e-4f,
			"stock_litesky's haze tag is parsed");
		gMapHaze[0] = gMapHaze[1] = gMapHaze[2] = 0.5f;
		float h[3];
		gCurrentShader = tagged; gPrevShader = -1; gFadeT = 1.0f;
		require(activeHazeColor(h) && fabsf(h[1] - 214.0f / 255.0f) < 1e-4f, "a tagged sky gives the fog its colour");
		gCurrentShader = plain;
		require(!activeHazeColor(h) && h[1] == 0.5f, "a sky without a tag leaves the map's fog");
		gCurrentShader = tagged; gPrevShader = plain; gFadeT = 0.5f;
		require(activeHazeColor(h) && fabsf(h[1] - (0.5f + 214.0f / 255.0f) * 0.5f) < 1e-4f,
			"the fog blends between the skies' colours through a crossfade");
		gFadeT = 0.75f; // the skies are 84% across here
		require(activeHazeColor(h) && fabsf(h[1] - (0.5f + (214.0f / 255.0f - 0.5f) * 0.84375f)) < 1e-4f,
			"the fog keeps pace with the skies through a crossfade");
		gFadeT = 1.0f; gPrevShader = -1;
		const char* mapArg[] = { "SetHaze", "map" };
		cmdSetHaze(NULL, 0, 2, mapArg);
		require(!activeHazeColor(h) && h[1] == 0.5f, "SetHaze(map) keeps the map's fog under a tagged sky");
		const std::string iniPath = "Release\\test_marmalade_haze.ini";
		require(savePrefsToFile(iniPath), "savePrefsToFile failed (haze)");
		resetPrefsToDefaults();
		require(!gMapHazeOnly && loadPrefsFromFile(iniPath) && gMapHazeOnly, "Haze=map ini round-trip");
		const char* rgb[] = { "SetHaze", "10", "20", "30" };
		cmdSetHaze(NULL, 0, 4, rgb);
		require(activeHazeColor(h) && fabsf(h[2] - 30.0f / 255.0f) < 1e-4f, "SetHaze(r, g, b) beats the sky's colour");
		cmdResetHaze(NULL, 0, 1, NULL);
		require(!gCustomHazeOn && !gMapHazeOnly && activeHazeColor(h) && fabsf(h[1] - 214.0f / 255.0f) < 1e-4f,
			"ResetHaze returns to the sky's colour");
		DeleteFileA(iniPath.c_str());
		resetPrefsToDefaults();
	}
	checkLiveHaze(camera);

	// Lighting: all 16 stock skies carry light tags; crossfades blend colour/dir and weight; SetLight/ResetLight/ini;
	// MarmaladeSkies_GetLighting ABI; Planet sync dims/tints shapes without brightening past the map's own Planet.
	{
		int stockCount = 0;
		for (size_t i = 0; i < gShaders.size(); ++i) {
			if (strncmp(gShaders[i].name.c_str(), "stock_", 6) == 0) {
				++stockCount;
				const float* d = gShaders[i].lightDir;
				const float len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
				require(gShaders[i].hasLight && fabsf(len - 1.0f) < 1e-3f, "every stock sky has a normalized light tag");
			}
		}
		require(stockCount == 16, "expected 16 stock skies with light tags");

		const int lite = findShaderIndex("stock_litesky");
		const int lush = findShaderIndex("stock_lushsky_night");
		const int night = findShaderIndex("stock_alienight");
		int plain = -1;
		for (int i = 0; i < (int)gShaders.size() && plain < 0; ++i) if (!gShaders[i].hasLight) plain = i;
		require(lite >= 0 && lush >= 0 && night >= 0 && plain >= 0, "light test fixtures present");

		SkyLightingInfo li;
		li.size = sizeof(li);
		char easeSkyA[8] = {};
		gEnabled = true; gMapStock = false;
		gCurrentShader = lite; gPrevShader = -1; gFadeT = 1.0f;
		stepLightStrength(0.50f, true, easeSkyA);
		require(MarmaladeSkies_GetLighting(&li) == 1 && li.active == 1 && fabsf(li.weight - 1.0f) < 1e-4f &&
			fabsf(li.sunColor[0] - 184.0f / 255.0f) < 1e-4f && fabsf(li.ambientColor[2] - 71.0f / 255.0f) < 1e-4f,
			"stock_litesky lighting exported");

		// Crossfade between two tagged skies blends colour and direction.
		gCurrentShader = lush; gPrevShader = lite; gFadeT = 0.5f;
		require(MarmaladeSkies_GetLighting(&li) == 1 && fabsf(li.weight - 1.0f) < 1e-4f &&
			fabsf(li.sunColor[1] - (184.0f * 0.0f + (179.0f + 96.0f) * 0.5f) / 255.0f) < 1e-4f &&
			fabsf(li.sunColor[2] - (170.0f + 36.0f) * 0.5f / 255.0f) < 1e-4f,
			"lighting blends across two tagged skies");

		// Sky lighting: easing from 0 on a new map sky (fake sky object).
		char easeSkyC[8] = {};
		gCurrentShader = lush; gPrevShader = -1; gFadeT = 1.0f;
		stepLightStrength(0.0f, true, easeSkyC);
		require(gLightStrengthApplied == 0.0f && MarmaladeSkies_GetLighting(&li) == 0,
			"new map sky starts lighting at 0 before easing in");
		stepLightStrength(0.25f, true, easeSkyC);
		require(fabsf(gLightStrengthApplied - 0.5f) < 1e-4f && MarmaladeSkies_GetLighting(&li) == 1 &&
			fabsf(li.weight - 0.5f) < 1e-4f,
			"sky lighting eases to 50% after 0.25 s");
		stepLightStrength(0.25f, true, easeSkyC);
		require(fabsf(gLightStrengthApplied - 1.0f) < 1e-4f && MarmaladeSkies_GetLighting(&li) == 1 &&
			fabsf(li.weight - 1.0f) < 1e-4f,
			"sky lighting reaches 100% after 0.50 s");

		// Crossfade from tagged sky to untagged sky ramps weight down.
		gCurrentShader = plain; gPrevShader = lush; gFadeT = 0.25f;
		stepLightStrength(0.0f, true, easeSkyC);
		require(MarmaladeSkies_GetLighting(&li) == 1 && fabsf(li.weight - 0.75f) < 1e-4f,
			"lighting weight ramps down toward untagged sky");
		gFadeT = 1.0f; gPrevShader = -1;
		stepLightStrength(0.25f, true, easeSkyC);
		require(MarmaladeSkies_GetLighting(&li) == 1 && li.weight > 0.0f && li.weight < 0.75f,
			"instant switch to untagged sky eases down instead of snapping");
		stepLightStrength(0.30f, true, easeSkyC);
		require(MarmaladeSkies_GetLighting(&li) == 0 && li.active == 0 && li.weight == 0.0f,
			"untagged sky finishes easing to map light");

		// SetLightStrength scales exported weight, clamps [0,1], round-trips LightStrength=, and never touches SetLight(map).
		gCurrentShader = lite;
		const char* strHalf[] = { "SetLightStrength", "0.5" };
		const char* strOver[] = { "SetLightStrength", "2.0" };
		const char* strLow[] = { "SetLightStrength", "-1.0" };
		const char* getStr[] = { "Get", "lightstrength" };
		require(!strcmp(cmdSetLightStrength(NULL, 0, 2, strHalf), "True") &&
			fabsf((float)atof(cmdGet(NULL, 0, 2, getStr)) - 0.5f) < 1e-4f,
			"SetLightStrength(0.5) stored and returned by Get");
		stepLightStrength(0.25f, true, easeSkyC);
		require(MarmaladeSkies_GetLighting(&li) == 1 && fabsf(li.weight - 0.5f) < 1e-4f,
			"SetLightStrength(0.5) eases exported weight to 0.5");
		cmdSetLightStrength(NULL, 0, 2, strOver);
		require(fabsf(gLightStrength - 1.0f) < 1e-4f, "SetLightStrength clamps high to 1.0");
		cmdSetLightStrength(NULL, 0, 2, strLow);
		require(fabsf(gLightStrength - 0.0f) < 1e-4f, "SetLightStrength clamps low to 0.0");
		stepLightStrength(0.50f, true, easeSkyC);
		require(MarmaladeSkies_GetLighting(&li) == 0 && li.weight == 0.0f,
			"SetLightStrength(0) eases to map light");
		cmdSetLightStrength(NULL, 0, 2, strHalf);
		const std::string iniPath = "Release\\test_marmalade_light.ini";
		require(savePrefsToFile(iniPath), "savePrefsToFile failed (lightstrength)");
		resetPrefsToDefaults();
		require(fabsf(gLightStrength - 1.0f) < 1e-4f && loadPrefsFromFile(iniPath) &&
			fabsf(gLightStrength - 0.5f) < 1e-3f, "LightStrength= ini round-trip");
		const char* strOne[] = { "SetLightStrength", "1.0" };
		cmdSetLightStrength(NULL, 0, 2, strOne);
		stepLightStrength(0.50f, true, easeSkyC);

		// SetLight(map), slider independence, ini round-trip, SetLight(RGB), ResetLight, disabled / mapstock easing.
		gCurrentShader = lite;
		const char* mapArg[] = { "SetLight", "map" };
		cmdSetLight(NULL, 0, 2, mapArg);
		const char* getLight[] = { "Get", "light" };
		cmdSetLightStrength(NULL, 0, 2, strHalf);
		require(gMapLightOnly && !strcmp(cmdGet(NULL, 0, 2, getLight), "map"),
			"SetLightStrength never clears SetLight(map)");
		stepLightStrength(0.50f, true, easeSkyC);
		require(MarmaladeSkies_GetLighting(&li) == 0 && !strcmp(cmdGet(NULL, 0, 2, getLight), "map"),
			"SetLight(map) keeps the map's lighting after ease");
		cmdSetLightStrength(NULL, 0, 2, strOne);
		require(savePrefsToFile(iniPath), "savePrefsToFile failed (light)");
		resetPrefsToDefaults();
		require(!gMapLightOnly && loadPrefsFromFile(iniPath) && gMapLightOnly, "Light=map ini round-trip");
		const char* customArg[] = { "SetLight", "200", "100", "50", "40", "30", "20", "1", "0", "0" };
		require(!strcmp(cmdSetLight(NULL, 0, 10, customArg), "True"), "SetLight(9 args) accepted");
		stepLightStrength(0.50f, true, easeSkyC);
		require(MarmaladeSkies_GetLighting(&li) == 1 && fabsf(li.sunColor[0] - 200.0f / 255.0f) < 1e-4f &&
			fabsf(li.sunDir[0] - 1.0f) < 1e-4f && fabsf(li.ambientColor[2] - 20.0f / 255.0f) < 1e-4f,
			"custom SetLight overrides sky tag");
		require(savePrefsToFile(iniPath), "savePrefsToFile failed (custom light)");
		resetPrefsToDefaults();
		require(loadPrefsFromFile(iniPath) && gCustomLightOn && gCustomLightHasDir &&
			fabsf(gCustomLightSun[0] - 200.0f / 255.0f) < 1e-3f && fabsf(gCustomLightDir[0] - 1.0f) < 1e-3f,
			"custom Light ini round-trip");
		cmdResetLight(NULL, 0, 1, NULL);
		stepLightStrength(0.0f, true, easeSkyC);
		require(!gCustomLightOn && !gMapLightOnly && MarmaladeSkies_GetLighting(&li) == 1 &&
			fabsf(li.sunColor[0] - 184.0f / 255.0f) < 1e-4f,
			"ResetLight returns to sky tag");
		gEnabled = false;
		stepLightStrength(0.25f, false, easeSkyC);
		require(MarmaladeSkies_GetLighting(&li) == 1 && fabsf(li.weight - 0.5f) < 1e-4f,
			"disabled plugin eases lighting down instead of snapping");
		stepLightStrength(0.25f, false, easeSkyC);
		require(MarmaladeSkies_GetLighting(&li) == 0, "disabled plugin finishes easing to map light");
		gEnabled = true;
		stepLightStrength(0.50f, true, easeSkyC);
		gMapStock = true;
		stepLightStrength(0.25f, false, easeSkyC);
		require(MarmaladeSkies_GetLighting(&li) == 1 && fabsf(li.weight - 0.5f) < 1e-4f,
			"map-stock sky eases lighting down instead of snapping");
		stepLightStrength(0.25f, false, easeSkyC);
		require(MarmaladeSkies_GetLighting(&li) == 0, "map-stock sky finishes easing to map light");
		gMapStock = false;
		DeleteFileA(iniPath.c_str());

		// Planet sync: bright day map dims/tints under sunset; dark night map never brightens under day sky; restore works.
		char fakePlanet[0x200] = {};
		const float dayDiff[3] = { 0.69f, 0.69f, 0.69f };
		const float dayAmb[3] = { 0.20f, 0.20f, 0.20f };
		memcpy(fakePlanet + 0x84, dayDiff, sizeof(dayDiff));
		memcpy(fakePlanet + 0x168, dayDiff, sizeof(dayDiff));
		memcpy(fakePlanet + 0x90, dayAmb, sizeof(dayAmb));
		char fakeSkyA[8] = {}, fakeSkyB[8] = {};
		gCurrentShader = lush; gFadeT = 1.0f; gPrevShader = -1;
		stepLightStrength(0.50f, true, fakeSkyA);
		activeSkyLighting(li);
		applyPlanetLighting(fakePlanet, fakeSkyA, li, true);
		const float* pd = (const float*)(fakePlanet + 0x168);
		const float* pa = (const float*)(fakePlanet + 0x90);
		const float dLum = 0.299f * pd[0] + 0.587f * pd[1] + 0.114f * pd[2];
		const float aLum = 0.299f * pa[0] + 0.587f * pa[1] + 0.114f * pa[2];
		require(pd[0] > pd[2] * 3.0f && dLum >= 0.69f * 0.80f - 1e-3f && dLum < 0.69f &&
			aLum >= 0.20f * 0.80f - 1e-3f && aLum < 0.20f,
			"day Planet tints warm and dims luminance (80%-100%) under sunset");
		applyPlanetLighting(fakePlanet, fakeSkyA, li, false);
		require(fabsf(pd[0] - 0.69f) < 1e-5f && fabsf(pa[0] - 0.20f) < 1e-5f, "Planet restores exact map light");

		const float nightDiff[3] = { 0.20f, 0.20f, 0.20f };
		const float nightAmb[3] = { 0.10f, 0.10f, 0.10f };
		memcpy(fakePlanet + 0x84, nightDiff, sizeof(nightDiff));
		memcpy(fakePlanet + 0x168, nightDiff, sizeof(nightDiff));
		memcpy(fakePlanet + 0x90, nightAmb, sizeof(nightAmb));
		gCurrentShader = lite;
		stepLightStrength(0.50f, true, fakeSkyB);
		activeSkyLighting(li);
		applyPlanetLighting(fakePlanet, fakeSkyB, li, true);
		const float pDiffLum = 0.299f * pd[0] + 0.587f * pd[1] + 0.114f * pd[2];
		const float pAmbLum = 0.299f * pa[0] + 0.587f * pa[1] + 0.114f * pa[2];
		require(pDiffLum <= 0.2001f && pAmbLum <= 0.1001f, "night Planet never brightens past map light under day sky");
		applyPlanetLighting(fakePlanet, fakeSkyB, li, false);

		// Review check 3: same Sky pointer, second Planet at same address with different +0x84/+0x90 values.
		memcpy(fakePlanet + 0x84, dayDiff, sizeof(dayDiff));
		memcpy(fakePlanet + 0x168, dayDiff, sizeof(dayDiff));
		memcpy(fakePlanet + 0x90, dayAmb, sizeof(dayAmb));
		gCurrentShader = night; gFadeT = 1.0f; gPrevShader = -1;
		stepLightStrength(0.50f, true, fakeSkyA);
		activeSkyLighting(li);
		applyPlanetLighting(fakePlanet, fakeSkyA, li, true);
		const float map2Diff[3] = { 0.40f, 0.30f, 0.20f };
		const float map2Amb[3] = { 0.15f, 0.12f, 0.10f };
		memcpy(fakePlanet + 0x84, map2Diff, sizeof(map2Diff));
		memcpy(fakePlanet + 0x168, map2Diff, sizeof(map2Diff));
		memcpy(fakePlanet + 0x90, map2Amb, sizeof(map2Amb));
		applyPlanetLighting(fakePlanet, fakeSkyA, li, true); // same fakeSkyA pointer!
		const float m2DiffOrigLum = 0.299f * map2Diff[0] + 0.587f * map2Diff[1] + 0.114f * map2Diff[2];
		const float m2AmbOrigLum = 0.299f * map2Amb[0] + 0.587f * map2Amb[1] + 0.114f * map2Amb[2];
		const float m2DiffLum = 0.299f * pd[0] + 0.587f * pd[1] + 0.114f * pd[2];
		const float m2AmbLum = 0.299f * pa[0] + 0.587f * pa[1] + 0.114f * pa[2];
		applyPlanetLighting(fakePlanet, fakeSkyA, li, false);
		printf("  same-addr Planet swap: activeLum=%.3f/%.3f restoredDiff=(%.2f,%.2f,%.2f) restoredAmb=(%.2f,%.2f,%.2f)\n",
			m2DiffLum, m2AmbLum, pd[0], pd[1], pd[2], pa[0], pa[1], pa[2]);
		require(m2DiffLum >= m2DiffOrigLum * 0.80f - 1e-3f && m2DiffLum <= m2DiffOrigLum + 1e-3f &&
			m2AmbLum >= m2AmbOrigLum * 0.80f - 1e-3f && m2AmbLum <= m2AmbOrigLum + 1e-3f &&
			fabsf(pd[0] - map2Diff[0]) < 1e-5f && fabsf(pd[1] - map2Diff[1]) < 1e-5f && fabsf(pd[2] - map2Diff[2]) < 1e-5f &&
			fabsf(pa[0] - map2Amb[0]) < 1e-5f && fabsf(pa[1] - map2Amb[1]) < 1e-5f && fabsf(pa[2] - map2Amb[2]) < 1e-5f,
			"same Sky pointer + new Planet at same address re-captures and restores new values");

		// Review check 1: night sky never drops below 80% of the map's luminance (both diffuse and ambient).
		memcpy(fakePlanet + 0x84, dayDiff, sizeof(dayDiff));
		memcpy(fakePlanet + 0x168, dayDiff, sizeof(dayDiff));
		memcpy(fakePlanet + 0x90, dayAmb, sizeof(dayAmb));
		applyPlanetLighting(fakePlanet, fakeSkyA, li, true);
		const float nDiffLum = 0.299f * pd[0] + 0.587f * pd[1] + 0.114f * pd[2];
		const float nAmbLum = 0.299f * pa[0] + 0.587f * pa[1] + 0.114f * pa[2];
		printf("  alienight on DX Planet: diffLum=%.3f (%.0f%%), ambLum=%.3f (%.0f%%)\n",
			nDiffLum, 100.0f * nDiffLum / 0.69f, nAmbLum, 100.0f * nAmbLum / 0.20f);
		require(nDiffLum >= 0.69f * 0.80f - 1e-3f && nDiffLum <= 0.69f + 1e-3f &&
			nAmbLum >= 0.20f * 0.80f - 1e-3f && nAmbLum <= 0.20f + 1e-3f,
			"night sky Planet lighting stays within 80%-100% of map luminance");

		// Six maps in a row, each with its Sky where the last one's was and its sun elsewhere, then one without a sun.
		static char mapSky[0x200], suns[6][0x200];
		static void* managerTable[0x70 / 4], * sunTable[0x28 / 4];
		void** manager = managerTable;
		void*** const managerAt = &manager;
		managerTable[0x6c / 4] = (void*)testManager;
		sunTable[0x24 / 4] = PLANET_PROCESS_QUERY;
		memcpy(mapSky + 0x4c, &managerAt, sizeof(managerAt));
		gCurrentShader = lush;
		stepLightStrength(0.50f, true, mapSky + 0xa0);
		int right = 0;
		for (int map = 0; map < 6; ++map) {
			char* const sun = suns[map];
			const float mapDiff[3] = { 0.74f - 0.1f * map, 0.30f, 0.20f + 0.1f * map };
			*(void***)sun = sunTable;
			*(int*)(sun + 0x164) = 6;
			memcpy(sun + 0x84, mapDiff, sizeof(mapDiff));
			memcpy(sun + 0x168, mapDiff, sizeof(mapDiff));
			memcpy(sun + 0x90, dayAmb, sizeof(dayAmb));
			const DWORD entry = (DWORD)(uintptr_t)sun ^ 0xdeadbeefu, * const list = &entry;
			*(int*)(gTestLights + 0x54) = 1;
			memcpy(gTestLights + 0x64, &list, sizeof(list));
			syncPlanetLighting(mapSky + 0xa0, true);
			MarmaladeSkies_GetLighting(&li);
			right += li.hasMapLight && colorEq(li.mapSunColor, mapDiff) && !colorEq((const float*)(sun + 0x168), mapDiff);
		}
		*(int*)(gTestLights + 0x54) = 0;
		syncPlanetLighting(mapSky + 0xa0, true);
		MarmaladeSkies_GetLighting(&li);
		printf("  same-addr Sky, new sun: %d of 6 maps give their own sun colour; without a sun: %s\n", right, li.hasMapLight ? "the last map's" : "none");
		require(right == 6 && !li.hasMapLight, "a Sky at the last map's address does not keep that map's sun");

		gLightSkyObj = NULL; gSavedPlanetCount = 0; gHasMapLight = false;
		gLightStrengthApplied = 0.0f; gLastLightValid = false; gLastLightRawWeight = 0.0f;
		resetPrefsToDefaults();
	}
	checkNothingWasted(camera);

	printf("GL smoke passed on %s (%s), all 30 shaders.\n", gGlRendererStr.c_str(), gGlVersionStr.c_str());
	wglMakeCurrent(NULL, NULL);
	wglDeleteContext(replacement);
	ReleaseDC(window, dc);
	DestroyWindow(window);
	UnregisterClassA(windowClass.lpszClassName, instance);
	return 0;
}
