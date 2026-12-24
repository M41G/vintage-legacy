// The browser's counterpart of Vintage/host.cpp: owns the canvas, the pictures and the frame around menu::Panel::Draw.
// WebGL2 straight, as ImGui's OpenGL backend would do it.
#include "game.hpp"
#include "Vintage/host.hpp"
#include "Vintage/bindings.hpp"
#include "Vintage/pixels.hpp"
#include "Vintage/weapon_model.hpp"
#include "Vintage/menu/defs.h"
#include "Vintage/menu/hud.h"
#include "Vintage/menu/menu.h"
#include "Vintage/menu/style.h"
#include "SDK/CVariables.hpp"
#include "imgui.h"
#include "imgui_internal.h"
#include <GLES3/gl3.h>
#include <emscripten.h>
#include <emscripten/html5.h>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace menu { extern bool unloadRequested; }

namespace vintage::host
{
	namespace
	{
		constexpr float PANEL_WIDTH = 720.0f, PANEL_HEIGHT = 600.0f; // style.h's layout
		constexpr float ROOM = 28.0f;            // left around it for its shadow
		constexpr float POPUP_ROOM = 10.0f;      // left around a popup: the page fades the canvas's last 8 pixels out
		constexpr float SHIPPED_MENU_SCALE = 2.0f; // configs/default.cfg's: drawn here as "fits the canvas"
		constexpr double REOPEN_AFTER = 900.0;   // ms

		GLuint program = 0, backdropProgram = 0, vertexArray = 0, vertexBuffer = 0, indexBuffer = 0;
		GLint  projection = -1;
		GLuint backdropChain[5] = {}, backdropTargets[5] = {}; // full size, then halved four times, as the game's back buffer is
		int    canvasWidth = 0, canvasHeight = 0;
		float  pixelRatio = 1.0f, appliedScale = 0.0f, fontsBuiltFor = 0.0f;
		bool   ready = false, pakReady = false;
		double closedAt = 0.0, lastFrame = 0.0;
		std::string clipboard;

		// a frame that would look like the last one isn't drawn, and after a while of those only every IDLE_STEP is worked out
		constexpr int    STILL_FRAMES = 60;
		constexpr double IDLE_STEP = 100.0; // ms
		uint64_t shownFrame = 0;
		int      still = 0;
		bool     pictureChanged = true;

		ImTextureID Id(GLuint texture) { return reinterpret_cast<ImTextureID>(uintptr_t(texture)); }
		GLuint      Name(void* picture) { return GLuint(reinterpret_cast<uintptr_t>(picture)); }

		GLuint Compile(const char* vertex, const char* fragment)
		{
			const GLuint made = glCreateProgram();
			for (const auto& [type, source] : { std::pair{ GL_VERTEX_SHADER, vertex }, std::pair{ GL_FRAGMENT_SHADER, fragment } }) {
				const GLuint shader = glCreateShader(type);
				glShaderSource(shader, 1, &source, nullptr);
				glCompileShader(shader);
				glAttachShader(made, shader);
			}
			glBindAttribLocation(made, 0, "position");
			glBindAttribLocation(made, 1, "uv");
			glBindAttribLocation(made, 2, "color");
			glLinkProgram(made);
			GLint linked = 0;
			glGetProgramiv(made, GL_LINK_STATUS, &linked);
			if (!linked)
				std::printf("[web] a shader would not link\n");
			return made;
		}

		GLuint MakeTexture(int width, int height, const void* rgba)
		{
			GLuint texture;
			glGenTextures(1, &texture);
			glBindTexture(GL_TEXTURE_2D, texture);
			for (const auto& [key, value] : { std::pair{ GL_TEXTURE_MIN_FILTER, GL_LINEAR }, std::pair{ GL_TEXTURE_MAG_FILTER, GL_LINEAR },
			                                  std::pair{ GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE }, std::pair{ GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE } })
				glTexParameteri(GL_TEXTURE_2D, key, value);
			glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
			return texture;
		}

		std::vector<unsigned> SwapRedBlue(const unsigned* pixels, size_t count) // the cheat's 0xAARRGGBB
		{
			std::vector<unsigned> out(count);
			for (size_t i = 0; i < count; ++i)
				out[i] = (pixels[i] & 0xFF00FF00) | (pixels[i] >> 16 & 0xFF) | (pixels[i] & 0xFF) << 16;
			return out;
		}

		void InitGraphics()
		{
			program = Compile(
				"#version 300 es\nuniform vec2 size; in vec2 position; in vec2 uv; in vec4 color; out vec2 at; out vec4 tint;"
				"void main() { at = uv; tint = color; gl_Position = vec4(position.x / size.x * 2.0 - 1.0, 1.0 - position.y / size.y * 2.0, 0, 1); }",
				"#version 300 es\nprecision mediump float; uniform sampler2D picture; in vec2 at; in vec4 tint; out vec4 pixel;"
				"void main() { pixel = tint * texture(picture, at); }");
			projection = glGetUniformLocation(program, "size");
			// a dark room with soft lights: something for the panel's glass to blur. The first row is the top, as in Direct3D
			backdropProgram = Compile(
				"#version 300 es\nout vec2 at; void main() { at = vec2(gl_VertexID & 1, gl_VertexID >> 1) * 2.0; gl_Position = vec4(at * 2.0 - 1.0, 0, 1); }",
				"#version 300 es\nprecision highp float; uniform float view; in vec2 at; out vec4 pixel;"
				"float light(vec2 spot, float reach) { vec2 off = (at - spot) * vec2(view, 1.0); return exp(-dot(off, off) / (reach * reach)); }"
				"float grain(vec2 p) { return fract(sin(dot(p, vec2(12.9898, 78.233))) * 43758.5453); }"
				"void main() { vec3 c = mix(vec3(.072, .078, .092), vec3(.030, .033, .041), at.y);"
				" c += vec3(.085, .100, .130) * light(vec2(.20, .10), .55) + vec3(.060, .066, .080) * light(vec2(.86, .72), .50)"
				"  + vec3(.050, .052, .060) * light(vec2(.55, .38), .28);"
				" pixel = vec4(c + (grain(gl_FragCoord.xy) - .5) / 128.0, 1); }");
			glGenVertexArrays(1, &vertexArray);
			glGenBuffers(1, &vertexBuffer);
			glGenBuffers(1, &indexBuffer);
			ImGuiIO& io = ImGui::GetIO();
			io.BackendRendererName = "vintage_webgl2";
			io.BackendFlags |= ImGuiBackendFlags_RendererHasVtxOffset | ImGuiBackendFlags_HasMouseCursors;
		}

		void PaintRoom(int width, int height)
		{
			glViewport(0, 0, width, height);
			glDisable(GL_SCISSOR_TEST);
			glDisable(GL_BLEND);
			glUseProgram(backdropProgram);
			glUniform1f(glGetUniformLocation(backdropProgram, "view"), float(width) / float(height));
			glBindVertexArray(0);
			glDrawArrays(GL_TRIANGLES, 0, 3);
		}

		void DrawBackdrop()
		{
			glDeleteTextures(5, backdropChain);
			glDeleteFramebuffers(5, backdropTargets);
			glGenFramebuffers(5, backdropTargets);
			const auto side = [](int full, int level) { return (std::max)(full >> level, 1); };
			for (int level = 0; level < 5; ++level) {
				const int width = side(canvasWidth, level), height = side(canvasHeight, level);
				backdropChain[level] = MakeTexture(width, height, nullptr);
				glBindFramebuffer(GL_FRAMEBUFFER, backdropTargets[level]);
				glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, backdropChain[level], 0);
				if (level > 0) {
					glBindFramebuffer(GL_READ_FRAMEBUFFER, backdropTargets[level - 1]);
					glBlitFramebuffer(0, 0, side(canvasWidth, level - 1), side(canvasHeight, level - 1), 0, 0, width, height, GL_COLOR_BUFFER_BIT, GL_LINEAR);
					continue;
				}
				PaintRoom(width, height);
			}
			glBindFramebuffer(GL_FRAMEBUFFER, 0);
		}

		void BuildFontTexture()
		{
			ImFontAtlas& atlas = *ImGui::GetIO().Fonts;
			const GLuint old = Name(atlas.TexID);
			glDeleteTextures(1, &old);
			unsigned char* pixels;
			int width, height;
			atlas.GetTexDataAsRGBA32(&pixels, &width, &height);
			atlas.SetTexID(Id(MakeTexture(width, height, pixels)));
			atlas.ClearTexData();
		}

		uint64_t Fingerprint(const ImDrawData& data)
		{
			uint64_t hash = 1469598103934665603ull;
			const auto add = [&](const void* bytes, size_t size) {
				const auto* at = static_cast<const unsigned char*>(bytes);
				for (; size >= 8; size -= 8, at += 8) {
					uint64_t word;
					std::memcpy(&word, at, 8);
					hash = (hash ^ word) * 1099511628211ull;
					hash ^= hash >> 32;
				}
				for (; size; --size, ++at)
					hash = (hash ^ *at) * 1099511628211ull;
			};
			for (const ImDrawList* list : data.CmdLists) {
				add(list->VtxBuffer.Data, size_t(list->VtxBuffer.Size) * sizeof(ImDrawVert));
				for (const ImDrawCmd& command : list->CmdBuffer) {
					add(&command.ClipRect, sizeof(command.ClipRect));
					add(&command.TextureId, sizeof(command.TextureId));
				}
			}
			return hash;
		}

		void Render(const ImDrawData& data)
		{
			glViewport(0, 0, canvasWidth, canvasHeight);
			glDisable(GL_SCISSOR_TEST);
			glClearColor(0, 0, 0, 0); // the web page shows around the menu
			glClear(GL_COLOR_BUFFER_BIT);
			glUseProgram(program);
			glUniform2f(projection, data.DisplaySize.x, data.DisplaySize.y);
			glEnable(GL_BLEND);
			glBlendEquation(GL_FUNC_ADD);
			glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
			glEnable(GL_SCISSOR_TEST);
			glActiveTexture(GL_TEXTURE0);
			glBindVertexArray(vertexArray);
			glBindBuffer(GL_ARRAY_BUFFER, vertexBuffer);
			glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, indexBuffer);
			for (int attribute = 0; attribute < 3; ++attribute)
				glEnableVertexAttribArray(attribute);
			for (const ImDrawList* list : data.CmdLists) {
				glBufferData(GL_ARRAY_BUFFER, list->VtxBuffer.size_in_bytes(), list->VtxBuffer.Data, GL_STREAM_DRAW);
				glBufferData(GL_ELEMENT_ARRAY_BUFFER, list->IdxBuffer.size_in_bytes(), list->IdxBuffer.Data, GL_STREAM_DRAW);
				unsigned offset = ~0u;
				for (const ImDrawCmd& command : list->CmdBuffer) {
					const int left = (std::max)(int(command.ClipRect.x), 0), top = (std::max)(int(command.ClipRect.y), 0);
					const int right = (std::min)(int(command.ClipRect.z), canvasWidth), bottom = (std::min)(int(command.ClipRect.w), canvasHeight);
					if (command.UserCallback || right <= left || bottom <= top)
						continue;
					if (offset != command.VtxOffset) { // WebGL has no base vertex
						offset = command.VtxOffset;
						const auto at = [&](size_t field) { return reinterpret_cast<void*>(offset * sizeof(ImDrawVert) + field); };
						glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(ImDrawVert), at(offsetof(ImDrawVert, pos)));
						glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(ImDrawVert), at(offsetof(ImDrawVert, uv)));
						glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(ImDrawVert), at(offsetof(ImDrawVert, col)));
					}
					glScissor(left, canvasHeight - bottom, right - left, bottom - top);
					glBindTexture(GL_TEXTURE_2D, Name(command.GetTexID()));
					glDrawElements(GL_TRIANGLES, command.ElemCount, GL_UNSIGNED_SHORT, reinterpret_cast<void*>(size_t(command.IdxOffset) * sizeof(ImDrawIdx)));
				}
			}
		}

		menu::Tab* FindTab(const char* name)
		{
			int count = 0;
			menu::Tab* tabs = const_cast<menu::Tab*>(menu::Tabs(count)); // defs.cpp's table isn't const itself
			const auto found = std::find_if(tabs, tabs + count, [&](const menu::Tab& tab) { return strcasecmp(tab.name, name) == 0; });
			return found == tabs + count ? nullptr : found;
		}

		// the Players page's pane until the pak is here: its models are looked for once only
		void DrawLoading(ImDrawList* drawList, ImVec2 topLeft, ImVec2 bottomRight)
		{
			const char* text = "Loading...";
			const ImVec2 size = ImGui::CalcTextSize(text);
			drawList->AddText(ImVec2((topLeft.x + bottomRight.x - size.x) * 0.5f, (topLeft.y + bottomRight.y - size.y) * 0.5f), menu::theme::TEXT_DIM, text);
		}

		// The canvas is all the screen there is: the panel stays in its middle, whatever its title bar or scale say
		void CentrePanel()
		{
			menu::Panel& panel = menu::Panel::Get();
			panel.dragging = false;
			const float drop = panel.GetSettings().screenWatermark ? 8.0f * appliedScale : 0.0f; // clear of the watermark above it
			panel.position = ImVec2((canvasWidth - PANEL_WIDTH * appliedScale) * 0.5f, (canvasHeight - PANEL_HEIGHT * appliedScale) * 0.5f + drop);
		}

		// and a menu opened at the mouse is moved off its edge, before the first frame that shows it
		void KeepPopupsInside()
		{
			const float room = POPUP_ROOM * pixelRatio;
			for (const ImGuiPopupData& popup : ImGui::GetCurrentContext()->OpenPopupStack)
				if (ImGuiWindow* window = popup.Window)
					ImGui::SetWindowPos(window, ImVec2((std::max)(room, (std::min)(window->Pos.x, canvasWidth - room - window->Size.x)),
					                                   (std::max)(room, (std::min)(window->Pos.y, canvasHeight - room - window->Size.y))));
		}

		void Tick()
		{
			const double now = emscripten_get_now();
			if (still >= STILL_FRAMES && now - lastFrame < IDLE_STEP && !menu::Panel::Get().GetSettings().screenWatermark) // it shows the frame rate
				return;
			ImGui::GetIO().DeltaTime = float(std::clamp((now - lastFrame) / 1000.0, 0.001, 0.1));
			lastFrame = now;
			Frame();
		}
	}

	void Init(IDirect3DDevice9*, HWND)
	{
		IMGUI_CHECKVERSION();
		ImGui::CreateContext();
		ImGuiIO& io = ImGui::GetIO();
		io.IniFilename = nullptr;
		io.DisplaySize = ImVec2(float(canvasWidth), float(canvasHeight));
		io.SetClipboardTextFn = [](void*, const char* text) {
			clipboard = text;
			EM_ASM({ navigator.clipboard?.writeText(UTF8ToString($0)).catch(() => {}); }, text);
		};
		io.GetClipboardTextFn = [](void*) { return clipboard.c_str(); };
		InitGraphics();
		menu::SetBranding("VINTAGE", "0.1.0");
		menu::Panel::Get().Init(1.0f);
		// the watermark and the keybind list sit top right: started off where they would cover the menu
		if (canvasWidth < canvasHeight * PANEL_WIDTH / PANEL_HEIGHT + 460.0f * pixelRatio)
			menu::Panel::Get().GetSettings().screenWatermark = menu::Panel::Get().GetSettings().screenKeybinds = false;
		web::FillPlayers();
		web::FillLineups();
		ready = true;
	}

	void Frame()
	{
		ImGuiIO& io = ImGui::GetIO();
		if (io.DisplaySize.x != canvasWidth || io.DisplaySize.y != canvasHeight || !backdropChain[0]) {
			io.DisplaySize = ImVec2(float(canvasWidth), float(canvasHeight));
			DrawBackdrop();
			pictureChanged = true;
		}
		const float fit = (std::min)({ canvasWidth / (PANEL_WIDTH + ROOM * 2.0f), canvasHeight / (PANEL_HEIGHT + ROOM * 2.0f), pixelRatio * 1.25f });
		const float wantedScale = (std::max)(fit * menu::MenuScale() / SHIPPED_MENU_SCALE, 0.3f);
		if (wantedScale != appliedScale || fontsBuiltFor != canvasHeight) {
			menu::Panel::Get().Rescale(wantedScale);
			BuildFontTexture();
			appliedScale = wantedScale;
			fontsBuiltFor = float(canvasHeight);
		}
		const bool blurred = menu::WantsBackdrop(IsOpen());
		menu::SetBackdrop(blurred ? Id(backdropChain[4]) : nullptr);
		menu::SetHudBackdrop(blurred ? Id(backdropChain[2]) : nullptr);

		ImGui::GetStyle().DisplaySafeAreaPadding = ImVec2(POPUP_ROOM * pixelRatio, POPUP_ROOM * pixelRatio); // tooltips
		ImGui::NewFrame();
		CentrePanel();
		menu::Panel::Get().Draw();
		KeepPopupsInside();
		menu::SyncToCheat();

		// the exit button: the menu goes, and comes back
		if (menu::UnloadRequested()) {
			menu::unloadRequested = menu::flushing = g_Vars.globals.hackUnload = false;
			if (IsOpen())
				menu::Panel::Get().ToggleVisibility();
		}
		if (IsOpen())
			closedAt = lastFrame;
		else if (lastFrame - closedAt > REOPEN_AFTER)
			menu::Panel::Get().ToggleVisibility();

		static int cursor = -1;
		if (cursor != ImGui::GetMouseCursor()) {
			cursor = ImGui::GetMouseCursor();
			EM_ASM({ Module.showCursor($0); }, cursor);
		}

		ImGui::Render();
		const ImDrawData& data = *ImGui::GetDrawData();
		const uint64_t frame = Fingerprint(data);
		if (frame == shownFrame && !pictureChanged) {
			++still;
			return;
		}
		shownFrame = frame;
		pictureChanged = false;
		still = 0;
		Render(data);
	}

	bool  IsReady() { return ready; }
	bool  IsOpen() { return ready && menu::Panel::Get().IsOpen(); }
	bool  IsTyping() { return ready && ImGui::GetIO().WantTextInput; }
	void  PushLog(const char* text) { EM_ASM({ Module.onMessage?.(UTF8ToString($0)); }, text); } // the page shows it: the game's log is a corner of the screen
	void* LoadLogo(const wchar_t*, int& width, int& height) // no picture files here: the VL mark stays
	{
		width = height = 0;
		return nullptr;
	}

	void Release(void* picture)
	{
		const GLuint texture = Name(picture);
		glDeleteTextures(1, &texture);
	}

	void* UpdatePicture(void* picture, const unsigned* pixels, int width, int height)
	{
		if (picture)
			Release(picture);
		if (!pixels || width <= 0 || height <= 0)
			return nullptr;
		pictureChanged = true; // a new texture can get the old one's name
		return Id(MakeTexture(width, height, SwapRedBlue(pixels, size_t(width) * height).data()));
	}

	// The pak's pictures of base weapons name the weapon instead ("7 0": item, paint kit): drawn with the same renderer as
	// the painted ones, so the grid needs no pictures of its own
	void* LoadTrimmed(const unsigned char* data, unsigned size, int& width, int& height,
	                  const std::function<void(std::vector<unsigned char>&, unsigned, unsigned)>&)
	{
		constexpr int WIDTH = 480, HEIGHT = 270, MOST_STEPS = 400;
		width = height = 0;
		weaponview::View view;
		if (std::sscanf(std::string(data, data + size).c_str(), "%d %d", &view.definition, &view.paintKit) != 2)
			return nullptr;
		view.painted = view.paintKit != 0;
		view.yaw = view.pitch = 0.0f;
		weaponview::WeaponModel model;
		for (int step = 0; step < MOST_STEPS && !model.Ready(); ++step) {
			model.Update(web::ReadFile, view, WIDTH, HEIGHT);
			if (model.Failed())
				return nullptr;
		}
		int left = WIDTH, top = HEIGHT, right = -1, bottom = -1;
		const auto& pixels = model.Pixels();
		for (int i = 0; i < int(pixels.size()); ++i)
			if (pixels[i] >> 24) {
				left = (std::min)(left, i % WIDTH), right = (std::max)(right, i % WIDTH);
				top = (std::min)(top, i / WIDTH), bottom = (std::max)(bottom, i / WIDTH);
			}
		if (right < left)
			return nullptr;
		width = right - left + 1;
		height = bottom - top + 1;
		std::vector<unsigned> cut(size_t(width) * height);
		for (int y = 0; y < height; ++y)
			std::copy_n(&pixels[size_t(top + y) * WIDTH + left], width, &cut[size_t(y) * width]);
		return UpdatePicture(nullptr, cut.data(), width, height);
	}

	// `data` is the picture's path in the pak (web/replace/Vintage)
	bool LoadCutout(const unsigned char* data, unsigned size, Cutout& cutout)
	{
		cutout = {};
		std::vector<unsigned char> file;
		weaponview::RgbaImage image;
		if (!web::ReadFile(std::string(reinterpret_cast<const char*>(data), size - 1), file) || !weaponview::decode_vtf(file, image, 2048))
			return false;
		std::vector<unsigned char> alpha(image.pixels.size());
		for (size_t i = 0; i < alpha.size(); ++i)
			alpha[i] = image.pixels[i] >> 24;
		const std::vector<unsigned char> band = pixels::InnerEdge(alpha, image.width, image.height, 5);
		std::vector<unsigned> mask(alpha.size()), rim(alpha.size());
		for (size_t i = 0; i < alpha.size(); ++i) {
			mask[i] = unsigned(alpha[i]) << 24 | 0xFFFFFF;
			rim[i] = unsigned(band[i]) << 24 | 0xFFFFFF;
		}
		cutout.picture = Id(MakeTexture(image.width, image.height, image.pixels.data()));
		cutout.mask = Id(MakeTexture(image.width, image.height, mask.data()));
		cutout.rim = Id(MakeTexture(image.width, image.height, rim.data()));
		cutout.width = image.width;
		cutout.height = image.height;
		return true;
	}
}

/* ---- what menu.js calls ---- */

using namespace vintage;

namespace { void Wake() { host::still = 0; } }

extern "C"
{
	EMSCRIPTEN_KEEPALIVE void vintage_size(int width, int height, float ratio) // device pixels
	{
		host::canvasWidth = (std::max)(width, 1);
		host::canvasHeight = (std::max)(height, 1);
		host::pixelRatio = ratio;
		host::pictureChanged = true;
		Wake();
		if (host::ready)
			host::Frame(); // a resized canvas is blank until something is drawn
	}

	EMSCRIPTEN_KEEPALIVE bool vintage_start()
	{
		EmscriptenWebGLContextAttributes attributes;
		emscripten_webgl_init_context_attributes(&attributes);
		attributes.majorVersion = 2;
		attributes.depth = attributes.antialias = false;
		attributes.failIfMajorPerformanceCaveat = true; // drawn by the processor it would stall the page
		EM_ASM({ specialHTMLTargets['!vintage'] = Module.canvas; });
		const auto context = emscripten_webgl_create_context("!vintage", &attributes);
		if (context <= 0)
			return false;
		emscripten_webgl_make_context_current(context);
		host::Init(nullptr, nullptr);
		if (auto* players = host::FindTab("Players"))
			players->pane = host::DrawLoading;
		emscripten_set_main_loop(host::Tick, 0, false);
		return true;
	}

	EMSCRIPTEN_KEEPALIVE void vintage_pak_ready()
	{
		web::FillSkins();
		if (auto* players = host::FindTab("Players"))
			players->pane = menu::DrawPlayersPreview;
		Wake();
	}

	EMSCRIPTEN_KEEPALIVE void vintage_run(bool run)
	{
		run ? emscripten_resume_main_loop() : emscripten_pause_main_loop();
		Wake();
	}

	EMSCRIPTEN_KEEPALIVE bool vintage_set_page(const char* name)
	{
		int count = 0;
		const menu::Tab* tab = host::FindTab(name);
		if (tab) {
			menu::Panel& panel = menu::Panel::Get();
			panel.pendingTabIndex = int(tab - menu::Tabs(count));
			panel.searchText[0] = '\0';
			panel.searchExpanded = false;
		}
		Wake();
		return tab;
	}

	EMSCRIPTEN_KEEPALIVE const char* vintage_page(int index) // names, null past the last; -1 the open one
	{
		int count = 0;
		const menu::Tab* tabs = menu::Tabs(count);
		if (index < 0)
			index = menu::Panel::Get().tabIndex;
		return index < count ? tabs[index].name : nullptr;
	}

	EMSCRIPTEN_KEEPALIVE void vintage_mouse(float x, float y, bool touch)
	{
		ImGui::GetIO().AddMouseSourceEvent(touch ? ImGuiMouseSource_TouchScreen : ImGuiMouseSource_Mouse);
		ImGui::GetIO().AddMousePosEvent(x, y);
		Wake();
	}

	EMSCRIPTEN_KEEPALIVE void vintage_button(int button, bool down)
	{
		ImGui::GetIO().AddMouseButtonEvent(button, down);
		Wake();
	}

	EMSCRIPTEN_KEEPALIVE void vintage_wheel(float x, float y)
	{
		ImGui::GetIO().AddMouseWheelEvent(x, y);
		Wake();
	}

	// what the wheel, or a finger, moving the content by `notches` does under the mouse: 2 scrolls a list with room left that
	// way, 1 works an ESP element or an item of a dialog, 0 nothing: the page scrolls
	EMSCRIPTEN_KEEPALIVE int vintage_scrolls(float notches)
	{
		const ImGuiContext& g = *ImGui::GetCurrentContext();
		if (ImGui::GetKeyOwner(ImGuiKey_MouseWheelY) != ImGuiKeyOwner_NoOwner)
			return 1;
		for (const ImGuiWindow* window = g.HoveredWindow; window; window = window->Flags & ImGuiWindowFlags_ChildWindow ? window->ParentWindow : nullptr)
			if (!(window->Flags & ImGuiWindowFlags_NoScrollWithMouse) && (notches > 0.0f ? window->Scroll.y > 0.0f : window->Scroll.y < window->ScrollMax.y))
				return 2;
		return g.OpenPopupStack.Size && g.HoveredIdPreviousFrame;
	}

	// which keys the menu needs: 2 all of them (a text field), 1 all but the ones that leave it (a dialog, a bind being set), 0 none
	EMSCRIPTEN_KEEPALIVE int vintage_keys() { return host::IsTyping() ? 2 : ImGui::GetCurrentContext()->OpenPopupStack.Size > 0; }

	EMSCRIPTEN_KEEPALIVE void vintage_key(const char* name, bool down, int modifiers) // ImGui's own key names; ctrl 1, shift 2, alt 4, super 8
	{
		ImGuiIO& io = ImGui::GetIO();
		io.AddKeyEvent(ImGuiMod_Ctrl, modifiers & 1);
		io.AddKeyEvent(ImGuiMod_Shift, modifiers & 2);
		io.AddKeyEvent(ImGuiMod_Alt, modifiers & 4);
		io.AddKeyEvent(ImGuiMod_Super, modifiers & 8);
		for (int key = ImGuiKey_NamedKey_BEGIN; key < ImGuiKey_NamedKey_END; ++key)
			if (std::strcmp(ImGui::GetKeyName(ImGuiKey(key)), name) == 0)
				io.AddKeyEvent(ImGuiKey(key), down);
		Wake();
	}

	EMSCRIPTEN_KEEPALIVE void vintage_text(const char* text)
	{
		ImGui::GetIO().AddInputCharactersUTF8(text);
		Wake();
	}

	EMSCRIPTEN_KEEPALIVE void vintage_paste(const char* text) { host::clipboard = text; }

	EMSCRIPTEN_KEEPALIVE void vintage_focus(bool focused)
	{
		ImGui::GetIO().AddFocusEvent(focused);
		Wake();
	}
}
