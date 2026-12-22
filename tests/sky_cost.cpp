// GPU cost of each 3D sky, dearest first, without the game: the plugin's own loader, noise and uniforms, timed on a
// hidden window. Use it to check a new or changed sky before a release, or to compare two versions of a folder.
// build.cmd cost [shader folder, default shaders] [part of a sky's name]     about 2 seconds a sky
// Close games and other GPU work first: they share the card and spoil the numbers.
#define MARMALADE_TEST 1
#include "../MarmaladeSkies.cpp"

static void die(const char* what, const char* detail = "") {
	fprintf(stderr, "sky_cost: %s %s\n", what, detail);
	exit(1);
}

int main(int argc, char** argv) {
	const char* folder = argc > 1 && argv[1][0] ? argv[1] : "shaders";
	const char* filter = argc > 2 ? argv[2] : "";
	const DWORD attributes = GetFileAttributesA(folder);
	if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY))
		die("no such folder:", folder);

	WNDCLASSA wc = {};
	wc.style = CS_OWNDC;
	wc.lpfnWndProc = DefWindowProcA;
	wc.hInstance = GetModuleHandleA(NULL);
	wc.lpszClassName = "MarmaladeSkiesSkyCost";
	RegisterClassA(&wc);
	HWND window = CreateWindowExA(0, wc.lpszClassName, "", WS_POPUP, 0, 0, 32, 32, NULL, NULL, wc.hInstance, NULL);
	HDC dc = window ? GetDC(window) : NULL;
	PIXELFORMATDESCRIPTOR pf = {};
	pf.nSize = (WORD)sizeof(pf);
	pf.nVersion = 1;
	pf.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
	pf.iPixelType = PFD_TYPE_RGBA;
	pf.cColorBits = 24;
	if (!dc || !SetPixelFormat(dc, ChoosePixelFormat(dc, &pf), &pf)) die("no OpenGL window");
	HGLRC context = wglCreateContext(dc);
	if (!context || !wglMakeCurrent(dc, context) || !ensureGLReady()) die("OpenGL did not start");
	if (!glfn.hasTimer) die("this graphics driver has no GPU timer");
	clearShaders(false);
	scanShaderDir(folder, "");

	// What the plugin draws per update for a 1920x1080 game: the screen and a border of 1/16 on each side.
	const int width = 1920 + 1920 / 16 * 2, height = 1080 + 1080 / 16 * 2;
	const float tanX = 1.7320508f * (float)width / 1920.0f, tanY = 1.7320508f * 9.0f / 16.0f * (float)height / 1080.0f;
	const float haze[3] = { 0.76f, 0.76f, 0.76f };
	gElapsed = 100.0;
	gHorizonBlend = 1.0f;
	GLuint texture = 0, target = 0, timer = 0;
	glGenTextures(1, &texture); // a test program, not the plugin: nothing else hands out texture ids here
	glBindTexture(GL_TEXTURE_2D, texture);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
	glfn.glGenFramebuffers(1, &target);
	glfn.glGenQueries(1, &timer);
	if (glfn.hasNoise) {
		glfn.glActiveTexture(GL_TEXTURE0 + NOISE_UNIT);
		glBindTexture(GL_TEXTURE_3D, TEX_ID_NOISE);
		bakeNoise(0);
	}
	glfn.glBindFramebuffer(GL_FRAMEBUFFER, target);
	glfn.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
	if (glfn.glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) die("no drawing target");
	glViewport(0, 0, width, height);
	glDisable(GL_BLEND);

	struct Row { std::string name; double ms[3], worst, load; };
	std::vector<Row> rows;
	const float pitches[3] = { 0.0f, 45.0f, 85.0f };
	for (const ShaderEntry& sky : gShaders) {
		if (!sky.useViewCache || sky.name.find(filter) == std::string::npos) continue;
		Row row = { sky.name, {}, 0.0, 0.0 };
		const double quality = sky.viewQuality ? sky.viewQuality / 100.0 : 1.0; // the "quality" tag: fewer pixels each way
		const double pixels = quality * quality;
		auto draw = [&](float yaw, float pitch) {
			const float fwd[3] = { sinf(yaw) * cosf(pitch), cosf(yaw) * cosf(pitch), sinf(pitch) };
			const float right[3] = { cosf(yaw) * tanX, -sinf(yaw) * tanX, 0.0f };
			const float up[3] = { -sinf(yaw) * sinf(pitch) * tanY, -cosf(yaw) * sinf(pitch) * tanY, cosf(pitch) * tanY };
			glfn.glUseProgram(sky.program);
			bindShaderUniforms(sky, 100, 1.0f / 60.0f, (float)width, (float)height, 1.0f, fwd, right, up, haze);
			glfn.glBeginQuery(GL_TIME_ELAPSED, timer);
			drawFullscreenQuad();
			glfn.glEndQuery(GL_TIME_ELAPSED);
			GLint ns = 0;
			glfn.glGetQueryObjectiv(timer, GL_QUERY_RESULT, &ns); // waits for the GPU
			return ns / 1e6;
		};
		for (DWORD start = GetTickCount(); GetTickCount() - start < 400;) draw(0.0f, 1.0f); // let the GPU's clock settle
		for (int p = 0; p < 3; ++p) {
			const float pitch = pitches[p] * 0.0174532925f;
			for (int heading = 0; heading < 4; ++heading) {
				double ms[9];
				for (double& m : ms) m = draw((float)heading * 1.5707963f, pitch);
				std::sort(ms, ms + 9);
				row.ms[p] += ms[4] * pixels / 4.0;
				row.worst = (std::max)(row.worst, ms[4] * pixels);
			}
			row.load = (std::max)(row.load, row.ms[p] * (sky.viewRate ? (std::min)(60, sky.viewRate) : 60) / 10.0);
		}
		rows.push_back(row);
	}
	if (glGetError() != GL_NO_ERROR) die("OpenGL reported an error; the numbers cannot be trusted");
	if (rows.empty()) die("no 3D sky to measure in", folder);
	std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) { return a.load > b.load; });
	printf("%s, 1920x1080, 120 degree view. GPU ms per update; load: percent of the GPU at Speed 1 and SkyRate 60, dearest view\n",
		(const char*)glGetString(GL_RENDERER));
	printf("%-28s%8s%8s%8s%8s%8s\n", "sky", "level", "45 up", "85 up", "worst", "load");
	for (const Row& r : rows)
		printf("%-28s%8.2f%8.2f%8.2f%8.2f%7.0f%%\n", r.name.c_str(), r.ms[0], r.ms[1], r.ms[2], r.worst, r.load);
	return 0;
}
