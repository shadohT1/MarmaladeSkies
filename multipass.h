// Shadertoy folders. Included by MarmaladeSkies.cpp after the shared GL helpers.
// A pass reads earlier buffers from this frame and all other buffers from the last.
static bool parseToyMap(const std::string& text, ShaderEntry& entry) {
	std::istringstream lines(text);
	std::string line, key, extra;
	ToyPass slots[5] = {};
	bool present[5] = {};
	while (std::getline(lines, line)) {
		std::istringstream row(line.substr(0, line.find('#')));
		if (!(row >> key)) continue;
		if (key == "world") {
			if (entry.worldSky || !(row >> entry.elevation) || row >> extra ||
				!_finite(entry.elevation) || fabsf(entry.elevation) >= 90) return false;
			entry.worldSky = true;
			continue;
		}
		if (key == "refresh") {
			if (entry.updateHz || !(row >> entry.updateHz) || row >> extra ||
				entry.updateHz < 1 || entry.updateHz > 240) return false;
			continue;
		}
		if (key == "loop") {
			if (entry.loopFrames || !(row >> entry.loopFrames) || row >> extra ||
				entry.loopFrames < 2) return false;
			continue;
		}
		if (key == "size") {
			if (entry.width || !(row >> entry.width >> entry.height) || row >> extra ||
				entry.width < 1 || entry.height < 1 || entry.width > 2048 || entry.height > 2048)
				return false;
			continue;
		}
		int slot = 4;
		if (key != "Image") {
			if (key.size() != 1 || key[0] < 'A' || key[0] > 'D') return false;
			slot = key[0] - 'A';
		}
		if (present[slot]) return false;
		present[slot] = true;
		slots[slot].slot = slot;
		for (char& input : slots[slot].inputs)
			if (!(row >> input) || !input || !strchr("ABCD-KM", input)) return false;
		if (row >> extra) return false;
	}
	if (!entry.width || !present[4]) return false;
	if (entry.loopFrames && (!entry.updateHz || entry.loopFrames > INT_MAX / (4 * entry.width * entry.height)))
		return false; // raw RGBA8 offsets must fit the 32-bit reader
	for (int i = 0; i < 5; ++i) {
		if (!present[i]) continue;
		for (char input : slots[i].inputs)
			if (input >= 'A' && input <= 'D' && !present[input - 'A']) return false;
		entry.passes.push_back(slots[i]);
	}
	return entry.passes.size() > 1;
}

static std::string toySource(const std::string& path) {
	std::string src = readTextFile(path.c_str());
	// Remove comments (including non-ASCII text) without shifting diagnostics.
	src = stripGlslComments(src);
	size_t pos = findVersionDirective(src);
	if (pos != std::string::npos) src.erase(pos, src.find('\n', pos) - pos);
	return src;
}

static bool loadToyFolder(const std::string& path, const std::string& name, bool bake = false) {
	ShaderEntry entry = {};
	entry.name = name;
	entry.path = path;
	entry.isShadertoy = entry.project2D = true;
	if (!parseToyMap(readTextFile((path + "\\channels.txt").c_str()), entry)) {
		print("MarmaladeSkies: invalid channels.txt in %s", path.c_str());
		return false;
	}
	if (!glfn.hasFbo || !gProjectProg || !glfn.glUniform3fv) {
		print("MarmaladeSkies: multipass unavailable for %s", name.c_str());
		return false;
	}
	if (entry.loopFrames && !bake) {
		WIN32_FILE_ATTRIBUTE_DATA info;
		if (!GetFileAttributesExA((path + "\\Image.rgba").c_str(), GetFileExInfoStandard, &info) ||
			info.nFileSizeHigh || info.nFileSizeLow != (DWORD)(entry.width * entry.height * 4 * entry.loopFrames)) {
			print("MarmaladeSkies: missing or wrong size %s/Image.rgba, bake the loop first", path.c_str());
			return false;
		}
	}
	std::string common = toySource(path + "\\Common.txt");
	if (entry.worldSky) {
		// A local adapter can change the source camera and preset defaults while
		// leaving the original tabs intact. Only expand this one literal include.
		std::string adapter = toySource(path + "\\Sky.glsl");
		const std::string marker = "#include \"Common.txt\"";
		size_t pos = adapter.find(marker);
		if (pos == std::string::npos || adapter.find(marker, pos + marker.size()) != std::string::npos) {
			print("MarmaladeSkies: expected one Common.txt include in %s/Sky.glsl", name.c_str());
			return false;
		}
		adapter.replace(pos, marker.size(), "\n#line 1 1\n" + common + "\n#line 1 3\n");
		common = SKY_RAY_SRC + adapter;
	}
	const std::string header = std::string("#version 420 compatibility\n") + SHADERTOY_UNIFORMS +
		"uniform sampler2D iChannel1, iChannel2, iChannel3;\n"
		"uniform float iFrameRate;\n#line 1 1\n" + common + "\n#line 1 2\n";
	// A world preset may keep expensive detail in a bounded image and shade
	// the rest from live rays. Apply game haze and opacity after composition.
	const std::string display = path + "\\Display.glsl";
	if (entry.worldSky && GetFileAttributesA(display.c_str()) != INVALID_FILE_ATTRIBUTES) {
		std::string src = header + toySource(display) +
			"\nuniform vec3 msSkyAxis;\n"
			"void main(){\n"
			"    vec3 d = normalize(vRay);\n"
			"    vec3 r = normalize(vec3(msSkyAxis.y, -msSkyAxis.x, 0.0));\n"
			"    vec3 local = vec3(dot(d,r), dot(d,cross(r,msSkyAxis)), -dot(d,msSkyAxis));\n"
			"    vec3 col = msDisplay(local, iChannel0);\n"
			"    float fog = exp(-max(d.z,0.0)*6.5) * uHorizonBlend;\n"
			"    gl_FragColor = vec4(mix(col,uHazeColor,fog), uAlpha);\n"
			"}\n";
		entry.program = linkProgram(VERTEX_SHADER_330_SRC, src.c_str(), display.c_str());
		if (!entry.program) return false;
		populateUniforms(entry);
		entry.locSkyAxis = glfn.glGetUniformLocation(entry.program, "msSkyAxis");
	}
	// Playback needs only the display program. Keep the pass list for
	// selection and crossfade routing, without compiling the ray tracer.
	if (entry.loopFrames && !bake) {
		gShaders.push_back(entry);
		return true;
	}
	for (auto& pass : entry.passes) {
		std::string file = pass.slot == 4 ? "Image.txt" : std::string("Buffer ") + char('A' + pass.slot) + ".txt";
		std::string label = name + "/" + file;
		std::string body = toySource(path + "\\" + file);
		if (body.empty()) {
			print("MarmaladeSkies: missing or empty %s", label.c_str());
			deletePrograms(entry);
			return false;
		}
		// Buffer alpha often carries metadata. Apply sky opacity only during projection.
		std::string src = header + body +
			"\nvoid main(){ vec4 msColor; mainImage(msColor, gl_FragCoord.xy); gl_FragColor = msColor; }\n";
		pass.program = linkProgram(VERTEX_SHADER_330_SRC, src.c_str(), label.c_str());
		if (!pass.program) {
			deletePrograms(entry);
			return false;
		}
		pass.isShadertoy = true;
		populateUniforms(pass);
		if (pass.music || memchr(pass.inputs, 'M', sizeof(pass.inputs))) entry.music = true;
		pass.locFrameRate = glfn.glGetUniformLocation(pass.program, "iFrameRate");
		for (int i = 0; i < 4; ++i) {
			char uniform[] = "iChannel0";
			uniform[8] = char('0' + i);
			pass.locChannel[i] = glfn.glGetUniformLocation(pass.program, uniform);
			const char input = pass.inputs[i];
			if (input == '-') continue;
			float* res = pass.resolutions + i * 3;
			res[0] = input == 'M' ? 512.f : input == 'K' ? 256.f : (float)entry.width;
			res[1] = input == 'M' ? 2.f : input == 'K' ? 3.f : (float)entry.height;
			res[2] = 1;
		}
	}
	gShaders.push_back(entry);
	return true;
}

static void scanToyFolders(const std::string& root) {
	std::vector<std::string> folders;
	WIN32_FIND_DATAA fd;
	HANDLE h = FindFirstFileA((root + "\\*").c_str(), &fd);
	if (h == INVALID_HANDLE_VALUE) return;
	do {
		if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || fd.cFileName[0] == '.') continue;
		std::string map = root + "\\" + fd.cFileName + "\\channels.txt";
		if (GetFileAttributesA(map.c_str()) != INVALID_FILE_ATTRIBUTES) folders.push_back(fd.cFileName);
	} while (FindNextFileA(h, &fd));
	FindClose(h);
	std::sort(folders.begin(), folders.end());
	for (const auto& folder : folders) loadToyFolder(root + "\\" + folder, folder);
}

struct ToyTarget {
	GLuint fbo, texture;
};
struct ToyTargets {
	ToyTarget slots[5]; // A..D and one scratch surface, also used for Image
	GLuint idle;
	float axis[3];
	double sinceUpdate;
	FILE* loop;
	std::vector<unsigned char> pixels;
	double loopStart;
	int loopIndex;
};
static ToyTargets gToyTargets[2] = {};

static void releaseToyTargets(int pair, bool deleteGL) {
	ToyTargets& targets = gToyTargets[pair];
	if (!targets.idle && !targets.loop) return;
	if (targets.loop) fclose(targets.loop);
	if (deleteGL) {
		for (auto& t : targets.slots) {
			if (t.fbo) glfn.glDeleteFramebuffers(1, &t.fbo);
			if (t.texture) glDeleteTextures(1, &t.texture);
		}
		if (targets.idle) glDeleteTextures(1, &targets.idle);
	}
	targets = {};
}

static void bindToyTexture(GLuint texture, GLint filter) {
	glBindTexture(GL_TEXTURE_2D, texture);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
}

static bool initToyTargets(const ShaderEntry& sh, int pair) {
	releaseToyTargets(pair, true);
	ToyTargets& targets = gToyTargets[pair];
	const GLuint base = 0x4D530020u + 8u * pair; // stay out of Tribes' low texture IDs
	glfn.glActiveTexture(GL_TEXTURE0);
	if (sh.loopFrames) {
		const int bytes = sh.width * sh.height * 4;
		if (fopen_s(&targets.loop, (sh.path + "\\Image.rgba").c_str(), "rb") ||
			fseek(targets.loop, 0, SEEK_END) || ftell(targets.loop) != bytes * sh.loopFrames) return false;
		targets.pixels.resize(bytes);
		targets.loopStart = gElapsed;
		targets.loopIndex = -1;
		targets.slots[4].texture = base + 4;
		bindToyTexture(base + 4, GL_LINEAR);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, sh.width, sh.height, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
		return true;
	}
	targets.idle = base + 5;
	bindToyTexture(targets.idle, GL_NEAREST);
	const unsigned char zeros[256 * 3 * 4] = {};
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 256, 3, 0, GL_RGBA, GL_UNSIGNED_BYTE, zeros);
	glClearColor(0, 0, 0, 0);
	for (const auto& pass : sh.passes) {
		ToyTarget& target = targets.slots[pass.slot];
		target.texture = base + pass.slot;
		bindToyTexture(target.texture, GL_LINEAR);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA32F, sh.width, sh.height, 0, GL_RGBA, GL_FLOAT, NULL);
		glfn.glGenFramebuffers(1, &target.fbo);
		if (!target.fbo) return false;
		glfn.glBindFramebuffer(GL_FRAMEBUFFER, target.fbo);
		glfn.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, target.texture, 0);
		if (glfn.glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) return false;
		glClear(GL_COLOR_BUFFER_BIT);
	}
	return true;
}

static bool renderToy(const ShaderEntry& sh, int pair, int frame, float dt, const GLint vp[4],
	GLint prevFbo, float alpha, bool forceBlend, const float* fwd, const float* right,
	const float* up, const float* haze) {
	ToyTargets& targets = gToyTargets[pair];
	if (frame == 0 && !initToyTargets(sh, pair)) {
		glfn.glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prevFbo);
		releaseToyTargets(pair, true);
		print("MarmaladeSkies: %s unavailable for %s",
			sh.loopFrames ? "Image.rgba or matching loop length" : "RGBA32F targets", sh.name.c_str());
		gPairFrame[pair] = -1; // retry only on reselection or reload
		return false;
	}
	if (frame < 0) return false;
	ToyTarget& scratch = targets.slots[4];
	if (frame == 0 && sh.worldSky) {
		// Freeze yaw once. Ignore the player's initial pitch, roll and zoom.
		float x = fwd[0], y = fwd[1];
		if (x*x + y*y < 1e-10f) { x = -right[1]; y = right[0]; }
		if (x*x + y*y < 1e-10f) y = 1;
		const float tilt = sh.elevation * 0.01745329252f;
		const float scale = cosf(tilt) / sqrtf(x*x + y*y);
		targets.axis[0] = x * scale;
		targets.axis[1] = y * scale;
		targets.axis[2] = sinf(tilt);
	}
	const float* axis = sh.worldSky ? targets.axis : NULL;
	auto project = [&]() {
		if (!sh.program) {
			drawProjectedTexture(scratch.texture, false, alpha, forceBlend, fwd, right, up, haze, axis);
			return;
		}
		setBlendState(alpha, forceBlend);
		glfn.glActiveTexture(GL_TEXTURE0);
		glBindTexture(GL_TEXTURE_2D, scratch.texture);
		glfn.glUseProgram(sh.program);
		const float res[12] = { (float)sh.width, (float)sh.height, 1 };
		bindShaderUniforms(sh, frame, dt, (float)vp[2], (float)vp[3], alpha, fwd, right, up, haze, res);
		if (sh.locAudio >= 0) glfn.glUniform1i(sh.locAudio, 0);
		if (sh.locSkyAxis >= 0) glfn.glUniform3f(sh.locSkyAxis, axis[0], axis[1], axis[2]);
		drawFullscreenQuad();
	};
	if (sh.loopFrames) {
		// Follow the animation clock, skipping stale frames after a stall.
		const int index = (int)fmod((gElapsed - targets.loopStart) * sh.updateHz, sh.loopFrames);
		const bool changed = index != targets.loopIndex;
		if (changed) {
			const int bytes = (int)targets.pixels.size();
			if (fseek(targets.loop, index * bytes, SEEK_SET) ||
				fread(targets.pixels.data(), 1, bytes, targets.loop) != (size_t)bytes) {
				print("MarmaladeSkies: cannot read %s/Image.rgba", sh.name.c_str());
				releaseToyTargets(pair, true);
				gPairFrame[pair] = -1;
				return false;
			}
			glfn.glActiveTexture(GL_TEXTURE0);
			glBindTexture(GL_TEXTURE_2D, scratch.texture);
			glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, sh.width, sh.height, GL_RGBA, GL_UNSIGNED_BYTE, targets.pixels.data());
			targets.loopIndex = index;
		}
		project();
		return changed;
	}
	if (sh.updateHz && frame > 0) {
		targets.sinceUpdate += dt;
		if (targets.sinceUpdate < 1.0 / sh.updateHz) {
			// A camera turn still needs a fresh projection on every game frame.
			project();
			return false; // keep the graph's iFrame and feedback unchanged
		}
		dt = (float)targets.sinceUpdate;
		targets.sinceUpdate = 0;
	}
	glViewport(0, 0, sh.width, sh.height);
	glDisable(GL_BLEND);
	for (const auto& pass : sh.passes) {
		glfn.glBindFramebuffer(GL_FRAMEBUFFER, scratch.fbo);
		// A fragment discarded by a pass must not expose the previous scratch owner.
		glClearColor(0, 0, 0, 0);
		glClear(GL_COLOR_BUFFER_BIT);
		glfn.glUseProgram(pass.program);
		bindShaderUniforms(pass, frame, dt, (float)sh.width, (float)sh.height, 1, fwd, right, up, haze, pass.resolutions);
		if (pass.locFrameRate >= 0) glfn.glUniform1f(pass.locFrameRate, dt > 0 ? 1.f / dt : 0);
		for (int i = 0; i < 4; ++i) {
			if (pass.locChannel[i] >= 0) glfn.glUniform1i(pass.locChannel[i], i);
			char input = pass.inputs[i];
			GLuint tex = input == 'M' ? gAudioTex : targets.idle;
			if (input >= 'A' && input <= 'D') tex = targets.slots[input - 'A'].texture;
			glfn.glActiveTexture(GL_TEXTURE0 + i);
			glBindTexture(GL_TEXTURE_2D, tex);
		}
		drawFullscreenQuad();
		// Publish immediately. The old surface is now free for the next pass.
		if (pass.slot < 4) std::swap(scratch, targets.slots[pass.slot]);
	}
	glfn.glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prevFbo);
	glViewport(vp[0], vp[1], vp[2], vp[3]);
	project();
	return true;
}
