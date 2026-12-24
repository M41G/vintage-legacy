#define NOMINMAX
#include "render.hpp"
#include <algorithm>
#include <mutex>

#include <unordered_map>
#include "../source.hpp"

#include "../Utils/XorStr.hpp"

#include "Textures/titlebar.h"
#include "Textures/weaponicons.h"
#include "Textures/pixeloperator8.h"

#pragma region DirectXRenderer

IDirect3DDevice9* Render::DirectX::device;
IDirect3DStateBlock9* Render::DirectX::state_block;
IDirect3DVertexDeclaration9* Render::DirectX::vert_dec;
IDirect3DVertexShader9* Render::DirectX::vert_shader;
IDirect3DVertexBuffer9* Render::DirectX::vert_buf;

bool Render::DirectX::initialized;
std::vector<font*> Render::DirectX::font_arr;
float Render::DirectX::scale = 1.f;

void Render::DirectX::set_menu_scale(float menuScale) {
	// fonts are rebuilt at the new size only when the zoom changes
	if (initialized && Fonts::menu.scale != menuScale) {
		for (auto font : font_arr) {
			font->invalidate();
			font->scale = menuScale;
			font->init();
		}
	}
	scale = menuScale;
}

void Render::DirectX::set_render_states() {
	device->SetVertexShader(nullptr);
	device->SetPixelShader(nullptr);
	device->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE);
	device->SetRenderState(D3DRS_LIGHTING, FALSE);
	device->SetRenderState(D3DRS_FOGENABLE, FALSE);
	device->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
	device->SetRenderState(D3DRS_FILLMODE, D3DFILL_SOLID);

	device->SetRenderState(D3DRS_ZENABLE, FALSE);
	device->SetRenderState(D3DRS_SCISSORTESTENABLE, TRUE);
	device->SetRenderState(D3DRS_ZWRITEENABLE, TRUE);
	device->SetRenderState(D3DRS_STENCILENABLE, FALSE);

	device->SetRenderState(D3DRS_MULTISAMPLEANTIALIAS, FALSE);
	device->SetRenderState(D3DRS_ANTIALIASEDLINEENABLE, FALSE);

	device->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
	device->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
	device->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, TRUE);
	device->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
	device->SetRenderState(D3DRS_SRCBLENDALPHA, D3DBLEND_INVDESTALPHA);
	device->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
	device->SetRenderState(D3DRS_DESTBLENDALPHA, D3DBLEND_ONE);

	device->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);
	device->SetRenderState(D3DRS_COLORWRITEENABLE, D3DCOLORWRITEENABLE_RED | D3DCOLORWRITEENABLE_GREEN |
		D3DCOLORWRITEENABLE_BLUE | D3DCOLORWRITEENABLE_ALPHA);
}

static HANDLE menuIconFont = nullptr; // removed on unload: it stacked up with every inject

void LoadFontFromResource(char* arr, const size_t size) {
	DWORD n_fonts;
	menuIconFont = AddFontMemResourceEx(arr, size, nullptr, &n_fonts);
}

// unload: the fonts and textures go, on the render thread. D3D9 refuses a Reset while any default-pool object is alive,
// so leaving them meant a black screen or crash on the next alt-tab or resolution change
void Render::DirectX::release() {
	if (!initialized)
		return;
	initialized = false;
	invalidate();
	if (menuIconFont) {
		RemoveFontMemResourceEx(menuIconFont);
		menuIconFont = nullptr;
	}
}

void Render::DirectX::init(IDirect3DDevice9* dev) {
	device = dev;

	LoadFontFromResource(menuicons, sizeof(menuicons));

	font_arr.push_back(&Fonts::menu);
	font_arr.push_back(&Fonts::menu_bold);
	font_arr.push_back(&Fonts::menu_small);
	font_arr.push_back(&Fonts::menu_pixel);
	font_arr.push_back(&Fonts::menu_icon);

	for (auto font : font_arr) {
		font->setup(device);
		font->init();
	}

	Textures::background->setup(device, background_texture, sizeof(background_texture), 2000, 2000);

	initialized = true;
}

void Render::DirectX::invalidate() {
	for (auto font : font_arr) {
		font->invalidate();
	}

	Textures::background->invalidate();
	Textures::logo->invalidate();
}

void Render::DirectX::restore(IDirect3DDevice9* dev) {
	device = dev;

	for (auto font : font_arr) {
		font->setup(device);
		font->init();
	}

	Textures::background->setup(device, background_texture, sizeof(background_texture), 2000, 2000);
}

// viewports and scissors travel in menu units: scaled on the way in, unscaled on the way out
static void ScaleViewport(D3DVIEWPORT9& vp, float by) {
	vp.X = DWORD(vp.X * by); vp.Y = DWORD(vp.Y * by);
	vp.Width = DWORD(vp.Width * by); vp.Height = DWORD(vp.Height * by);
}

void Render::DirectX::set_viewport(D3DVIEWPORT9 vp) {
	ScaleViewport(vp, scale);
	device->SetViewport(&vp);
}

D3DVIEWPORT9 Render::DirectX::get_viewport() {
	D3DVIEWPORT9 vp;
	device->GetViewport(&vp);
	ScaleViewport(vp, 1.f / scale);
	return vp;
}

void Render::DirectX::set_scissor_rect(D3DVIEWPORT9 vp) {
	ScaleViewport(vp, scale);
	RECT rec;
	rec.left = static_cast<LONG>(vp.X);
	rec.top = static_cast<LONG>(vp.Y);
	rec.right = static_cast<LONG>(vp.X + vp.Width);
	rec.bottom = static_cast<LONG>(vp.Y + vp.Height);

	device->SetRenderState(D3DRS_SCISSORTESTENABLE, TRUE);
	device->SetScissorRect(&rec);
}

D3DVIEWPORT9 Render::DirectX::get_scissor_rect() {
	RECT rec;
	device->GetScissorRect(&rec);

	D3DVIEWPORT9 vp = { rec.left, rec.top, rec.right, rec.bottom, 0.f, 1.0f };
	ScaleViewport(vp, 1.f / scale);
	return vp;
}

void Render::DirectX::reset_scissor_rect() {
	RECT rec;
	rec.left = static_cast<LONG>(0);
	rec.top = static_cast<LONG>(0);
	rec.right = static_cast<LONG>(Render::GetScreenSize().x);
	rec.bottom = static_cast<LONG>(Render::GetScreenSize().y);

	device->SetScissorRect(&rec);
	device->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
}

struct vertice {
	float x, y, z, rhw;
	DWORD c;
};

void Render::DirectX::rect(Vector2D pos, Vector2D size, Color c) {
	pos *= scale; size *= scale;
	vertice verts[5] = {
		{ int(pos.x), int(pos.y), 0.01f, 0.01f, c.ToARGB() },
		{ int(pos.x + size.x), int(pos.y), 0.01f, 0.01f, c.ToARGB() },
		{ int(pos.x + size.x), int(pos.y + size.y), 0.01f, 0.01f, c.ToARGB() },
		{ int(pos.x), int(pos.y + size.y), 0.01f, 0.01f, c.ToARGB() },
		{ int(pos.x), int(pos.y), 0.01f, 0.01f, c.ToARGB() }
	};

	device->SetTexture(0, nullptr);
	device->DrawPrimitiveUP(D3DPT_LINESTRIP, 4, &verts, 20);
}

void Render::DirectX::rect_fill(Vector2D pos, Vector2D size, Color c) {
	pos *= scale; size *= scale;
	vertice verts[4] = {
		{ int(pos.x), int(pos.y), 0.01f, 0.01f, c.ToARGB() },
		{ int(pos.x + size.x), int(pos.y), 0.01f, 0.01f, c.ToARGB() },
		{ int(pos.x), int(pos.y + size.y), 0.01f, 0.01f, c.ToARGB() },
		{ int(pos.x + size.x), int(pos.y + size.y), 0.01f, 0.01f, c.ToARGB() }
	};

	device->SetTexture(0, nullptr);
	device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, &verts, 20);
}

void Render::DirectX::triangle(Vector2D pos1, Vector2D pos2, Vector2D pos3, Color c) {
	pos1 *= scale; pos2 *= scale; pos3 *= scale;
	vertice verts[4] = {
		{ int(pos1.x), int(pos1.y), 0.01f, 0.01f, c.ToARGB() },
		{ int(pos2.x), int(pos2.y), 0.01f, 0.01f, c.ToARGB() },
		{ int(pos3.x), int(pos3.y), 0.01f, 0.01f, c.ToARGB() },
		{ int(pos1.x), int(pos1.y), 0.01f, 0.01f, c.ToARGB() },
	};

	device->SetRenderState(D3DRS_MULTISAMPLEANTIALIAS, TRUE);
	device->SetRenderState(D3DRS_ANTIALIASEDLINEENABLE, TRUE);
	device->SetTexture(0, nullptr);
	device->DrawPrimitiveUP(D3DPT_LINESTRIP, 3, &verts, 20);
	device->SetRenderState(D3DRS_MULTISAMPLEANTIALIAS, FALSE);
	device->SetRenderState(D3DRS_ANTIALIASEDLINEENABLE, FALSE);
}

void Render::DirectX::triangle_filled(Vector2D pos1, Vector2D pos2, Vector2D pos3, Color c) {
	pos1 *= scale; pos2 *= scale; pos3 *= scale;
	vertice verts[3] = {
		{ int(pos1.x), int(pos1.y), 0.01f, 0.01f, c.ToARGB() },
		{ int(pos2.x), int(pos2.y), 0.01f, 0.01f, c.ToARGB() },
		{ int(pos3.x), int(pos3.y), 0.01f, 0.01f, c.ToARGB() },
	};

	device->SetRenderState(D3DRS_MULTISAMPLEANTIALIAS, TRUE);
	device->SetRenderState(D3DRS_ANTIALIASEDLINEENABLE, TRUE);
	device->SetTexture(0, nullptr);
	device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 1, &verts, 20);
	device->SetRenderState(D3DRS_MULTISAMPLEANTIALIAS, FALSE);
	device->SetRenderState(D3DRS_ANTIALIASEDLINEENABLE, FALSE);
}

void Render::DirectX::polygon_gradient(Vector2D pos1, Vector2D pos2, Vector2D pos3, Vector2D pos4, Color c_a, Color c_b) {
	pos1 *= scale; pos2 *= scale; pos3 *= scale; pos4 *= scale;
	vertice verts[4] = {
		{ int(pos1.x), int(pos1.y), 0.01f, 0.01f, c_a.ToARGB() },
		{ int(pos2.x), int(pos2.y), 0.01f, 0.01f, c_a.ToARGB() },
		{ int(pos3.x), int(pos3.y), 0.01f, 0.01f, c_b.ToARGB() },
		{ int(pos4.x), int(pos4.y), 0.01f, 0.01f, c_b.ToARGB() },
	};

	device->SetTexture(0, nullptr);
	device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, &verts, 20);
}

void Render::DirectX::gradient_v(Vector2D pos, Vector2D size, Color c_a, Color c_b) {
	pos *= scale; size *= scale;
	vertice verts[4] = {
		{ int(pos.x), int(pos.y), 0.01f, 0.01f, c_a.ToARGB() },
		{ int(pos.x + size.x), int(pos.y), 0.01f, 0.01f, c_a.ToARGB() },
		{ int(pos.x), int(pos.y + size.y), 0.01f, 0.01f, c_b.ToARGB() },
		{ int(pos.x + size.x), int(pos.y + size.y), 0.01f, 0.01f, c_b.ToARGB() }
	};

	device->SetTexture(0, nullptr);
	device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, &verts, 20);
}

void Render::DirectX::gradient_multi_color(Vector2D pos, Vector2D size, Color c_a, Color c_b, Color c_c, Color c_d) {
	pos *= scale; size *= scale;
	vertice verts[5] = {
		{ int(pos.x), int(pos.y), 0.01f, 0.01f, c_a.ToARGB() },
		{ int(pos.x + size.x), int(pos.y), 0.01f, 0.01f, c_b.ToARGB() },
		{ int(pos.x + size.x), int(pos.y + size.y), 0.01f, 0.01f, c_c.ToARGB() },
		{ int(pos.x), int(pos.y + size.y), 0.01f, 0.01f, c_d.ToARGB() },
		{ int(pos.x), int(pos.y), 0.01f, 0.01f, c_a.ToARGB() }
	};

	device->SetTexture(0, nullptr);
	device->DrawPrimitiveUP(D3DPT_LINESTRIP, 4, &verts, 20);
}

void Render::DirectX::gradient_multi_color_filled(Vector2D pos, Vector2D size, Color c_a, Color c_b, Color c_c, Color c_d) {
	pos *= scale; size *= scale;
	vertice verts[4] = {
		{ int(pos.x), int(pos.y), 0.01f, 0.01f, c_a.ToARGB() },
		{ int(pos.x + size.x), int(pos.y), 0.01f, 0.01f, c_b.ToARGB() },
		{ int(pos.x), int(pos.y + size.y), 0.01f, 0.01f, c_c.ToARGB() },
		{ int(pos.x + size.x), int(pos.y + size.y), 0.01f, 0.01f, c_d.ToARGB() }
	};

	device->SetTexture(0, nullptr);
	device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, &verts, 20);
}

void Render::DirectX::gradient_h(Vector2D pos, Vector2D size, Color c_a, Color c_b) {
	pos *= scale; size *= scale;
	vertice verts[4] = {
		{ int(pos.x), int(pos.y), 0.01f, 0.01f, c_a.ToARGB() },
		{ int(pos.x + size.x), int(pos.y), 0.01f, 0.01f, c_b.ToARGB() },
		{ int(pos.x), int(pos.y + size.y), 0.01f, 0.01f, c_a.ToARGB() },
		{ int(pos.x + size.x), int(pos.y + size.y), 0.01f, 0.01f, c_b.ToARGB() }
	};

	device->SetTexture(0, nullptr);
	device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, &verts, 20);
}

void Render::DirectX::line(Vector2D a, Vector2D b, Color c) {
	a *= scale; b *= scale;
	vertice verts[2] = {
		{ (int)a.x, (int)a.y, 0.01f, 0.01f, c.ToARGB() },
		{ (int)b.x, (int)b.y, 0.01f, 0.01f, c.ToARGB() }
	};

	device->SetTexture(0, nullptr);
	device->DrawPrimitiveUP(D3DPT_LINELIST, 1, &verts, 20);
}

void Render::DirectX::arc(Vector2D center, float radius, float multiplier, Color c, bool antialias) {
	center *= scale; radius *= scale;
	const auto d3d_col = c.ToARGB();
	const float pi = D3DX_PI * multiplier;
	const auto step_angle = pi / 180;
	const auto segments = 64;
	const auto verts = (vertice*)_malloca(sizeof(vertice) * (segments + 2));

	if (verts == nullptr)
		return;

	for (auto i = 0; i < segments + 2; i++) {
		verts[i].x = (center.x - radius * std::cos(i * (2 * pi / segments)));
		verts[i].y = (center.y - radius * std::sin(i * (2 * pi / segments)));
		verts[i].z = 0;
		verts[i].rhw = 1;
		verts[i].c = d3d_col;
	}

	for (auto i = 0; i < segments + 2; i++) {
		verts[i].x = center.x + std::cos(step_angle) * (verts[i].x - center.x) - std::sin(step_angle) * (verts[i].y - center.y);
		verts[i].y = center.y + std::sin(step_angle) * (verts[i].x - center.x) + std::cos(step_angle) * (verts[i].y - center.y);
	}

	device->SetRenderState(D3DRS_MULTISAMPLEANTIALIAS, antialias);
	device->SetRenderState(D3DRS_ANTIALIASEDLINEENABLE, antialias);

	device->SetTexture(0, nullptr);
	device->DrawPrimitiveUP(D3DPT_LINESTRIP, segments, verts, 20);

	device->SetRenderState(D3DRS_MULTISAMPLEANTIALIAS, FALSE);
	device->SetRenderState(D3DRS_ANTIALIASEDLINEENABLE, FALSE);
}

void Render::DirectX::circle_filled(Vector2D center, float radius, int rotate, int type, bool smoothing, int resolution, Color c) {
	center *= scale; radius *= scale;
	device->SetRenderState(D3DRS_MULTISAMPLEANTIALIAS, TRUE);
	device->SetRenderState(D3DRS_ANTIALIASEDLINEENABLE, TRUE);

	std::vector<vertice> circle(resolution + 2);
	float angle = rotate * D3DX_PI / 180;
	float pi;

	if (type == 0) pi = D3DX_PI;        // Full circle
	if (type == 1) pi = D3DX_PI / 2;      // 1/2 circle
	if (type == 2) pi = D3DX_PI / 4;   // 1/4 circle

	circle[0].x = center.x;
	circle[0].y = center.y;
	circle[0].z = 0;
	circle[0].rhw = 1;
	circle[0].c = c.ToARGB();

	for (int i = 1; i < resolution + 2; i++) {
		circle[i].x = (float)(center.x - radius * cos(pi * ((i - 1) / (resolution / 2.0f))));
		circle[i].y = (float)(center.y - radius * sin(pi * ((i - 1) / (resolution / 2.0f))));
		circle[i].z = 0;
		circle[i].rhw = 1;
		circle[i].c = c.ToARGB();
	}

	// Rotate matrix
	int _res = resolution + 2;

	// rotate the circle's points about its centre
	for (int i = 0; i < _res; i++) {
		circle[i].x = center.x + cos(angle) * (circle[i].x - center.x) - sin(angle) * (circle[i].y - center.y);
		circle[i].y = center.y + sin(angle) * (circle[i].x - center.x) - cos(angle) * (circle[i].y - center.y);
	}

	device->CreateVertexBuffer((resolution + 2) * sizeof(vertice), D3DUSAGE_WRITEONLY, D3DFVF_XYZRHW | D3DFVF_DIFFUSE, D3DPOOL_DEFAULT, &vert_buf, NULL);

	void* pVertices;
	vert_buf->Lock(0, (resolution + 2) * sizeof(vertice), (void**)&pVertices, 0);
	memcpy(pVertices, &circle[0], (resolution + 2) * sizeof(vertice));
	vert_buf->Unlock();

	device->SetTexture(0, NULL);
	device->SetPixelShader(NULL);
	device->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
	device->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
	device->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);

	device->SetStreamSource(0, vert_buf, 0, sizeof(vertice));
	device->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE);
	device->DrawPrimitive(D3DPT_TRIANGLEFAN, 0, resolution);

	if (vert_buf != NULL)
		vert_buf->Release();

	device->SetRenderState(D3DRS_MULTISAMPLEANTIALIAS, FALSE);
	device->SetRenderState(D3DRS_ANTIALIASEDLINEENABLE, FALSE);
}

void Render::DirectX::circle_gradient(Vector2D center, float radius, int rotate, int type, int resolution, Color color, Color color2) {
	center *= scale; radius *= scale;
	LPDIRECT3DVERTEXBUFFER9 g_pVB2;

	std::vector<vertice> circle(resolution + 2);

	float angle = rotate * D3DX_PI / 180, pi = D3DX_PI;

	circle[0].x = center.x;
	circle[0].y = center.y;
	circle[0].z = 0;
	circle[0].rhw = 1;
	circle[0].c = color2.ToARGB();

	for (int i = 1; i < resolution + 2; i++)
	{
		circle[i].x = (float)(center.x - radius * cos(pi * ((i - 1) / (resolution / 2.0f))));
		circle[i].y = (float)(center.y - radius * sin(pi * ((i - 1) / (resolution / 2.0f))));
		circle[i].z = 0;
		circle[i].rhw = 1;
		circle[i].c = color.ToARGB();
	}

	// Rotate matrix 
	int _res = resolution + 2;
	for (int i = 0; i < _res; i++)
	{
		circle[i].x = center.x + cos(angle) * (circle[i].x - center.x) - sin(angle) * (circle[i].y - center.y);
		circle[i].y = center.y + sin(angle) * (circle[i].x - center.x) + cos(angle) * (circle[i].y - center.y);
	}

	device->CreateVertexBuffer((resolution + 2) * sizeof(vertice), D3DUSAGE_WRITEONLY, D3DFVF_XYZRHW | D3DFVF_DIFFUSE, D3DPOOL_DEFAULT, &g_pVB2, NULL);

	VOID* pVertices;
	g_pVB2->Lock(0, (resolution + 2) * sizeof(vertice), (void**)&pVertices, 0);
	memcpy(pVertices, &circle[0], (resolution + 2) * sizeof(vertice));
	g_pVB2->Unlock();

	device->SetTexture(0, NULL);
	device->SetPixelShader(NULL);
	device->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
	device->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
	device->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);

	device->SetStreamSource(0, g_pVB2, 0, sizeof(vertice));
	device->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE);
	device->DrawPrimitive(D3DPT_TRIANGLEFAN, 0, resolution);
	if (g_pVB2 != NULL)
		g_pVB2->Release();
}

void Render::DirectX::begin() {
	state_block = nullptr;
	if (FAILED(device->CreateStateBlock(D3DSBT_PIXELSTATE, &state_block)) || !state_block)
		return;

	state_block->Capture();
	device->GetVertexDeclaration(&vert_dec);
	device->GetVertexShader(&vert_shader);

	set_render_states();
}

void Render::DirectX::end() {
	if (!state_block)
		return;
	state_block->Apply();
	state_block->Release();
	state_block = nullptr;

	device->SetVertexDeclaration(vert_dec);
	device->SetVertexShader(vert_shader);
	// the Get calls in begin() added a reference each; dropping them stops a leak every frame
	if (vert_dec)
		vert_dec->Release();
	if (vert_shader)
		vert_shader->Release();
	vert_dec = nullptr;
	vert_shader = nullptr;
}
#pragma endregion

#pragma region EngineRender

// ctor.
Render::Engine::Font::Font(const std::string& name, int s, int w, int flags) {
	m_handle = Interfaces::m_pSurface->CreateFont_();
	Interfaces::m_pSurface->SetFontGlyphSet(m_handle, name.data(), s, w, 0, 0, flags);
	m_size = size(XorStr("A"));
}

// ctor.
Render::Engine::Font::Font(HFont font) {
	m_handle = font;
	m_size = size(XorStr("A"));
}

void Render::Engine::Font::string(int x, int y, Color color, const std::string& text, StringFlags_t flags /*= Render::DirectX::ALIGN_LEFT */) {
	wstring(x, y, color, Math::MultiByteToWide(text), flags);
}

//void Render::Engine::Font::string( int x, int y, Color color, const std::stringstream& text, StringFlags_t flags /*= Render::DirectX::ALIGN_LEFT */ ) {
//	wstring( x, y, color, Math::MultiByteToWide( text.str( ) ), flags );
//}

void Render::Engine::Font::wstring(int x, int y, Color color, const std::wstring& text, StringFlags_t flags /*= Render::DirectX::ALIGN_LEFT */) {
	int w, h;

	Interfaces::m_pSurface->GetTextSize(m_handle, text.c_str(), w, h);
	Interfaces::m_pSurface->DrawSetTextFont(m_handle);
	Interfaces::m_pSurface->DrawSetTextColor(Tone(color));

	if (flags & Render::Engine::ALIGN_RIGHT)
		x -= w;

	if (flags & Render::Engine::ALIGN_CENTER)
		x -= w / 2;

	Interfaces::m_pSurface->DrawSetTextPos(x, y);
	Interfaces::m_pSurface->DrawPrintText(text.c_str(), (int)text.size());
}

Render::Engine::FontSize_t Render::Engine::Font::size(const std::string& text) {
	return wsize(Math::MultiByteToWide(text));
}

Render::Engine::FontSize_t Render::Engine::Font::wsize(const std::wstring& text) {
	FontSize_t res;
	Interfaces::m_pSurface->GetTextSize(m_handle, text.data(), res.m_width, res.m_height);
	return res;
}

namespace Render::Engine {
	Font esp;
	Font name;
	Font name_bold;
	Font pixel;
	Font pixel_reg;
	int pixelLine = 8;
	Font console;
	Font hud;
	Font segoe;
	Font cs;
	Font cs_small;
	Font esp_small;
	Font cs_large;
	Font damage;
	Font icon;
	Font indi;
	Font indi_title;
	Font indi_desc;
	Font indi_value;
	Font watermark;

	int m_width;
	int m_height;
}

// Smallest Pixel-7 (Style-7, "freeware for personal use only", so not shipped): used for the ESP's pixel text
// when its file sits in vintage_fonts\ in the game folder, else the built-in Small Fonts / Pixel Operator 8
static bool smallestPixel = false;

void Render::Engine::Initialise() {
	LoadFontFromResource(weaponicons, sizeof(weaponicons));
	LoadFontFromResource(pixeloperator8, sizeof(pixeloperator8));
	smallestPixel = AddFontResourceExA("vintage_fonts\\smallest_pixel-7.ttf", FR_PRIVATE, nullptr) > 0;

	ScaleEspFonts(100);
	pixel = smallestPixel ? Font(XorStr("Smallest Pixel-7"), 10, FW_NORMAL, FONTFLAG_OUTLINE)
		: Font(XorStr("Small Fonts"), 8, FW_NORMAL, FONTFLAG_OUTLINE);
	SyncScreen();
}

void Render::Engine::SmoothCircle(float x, float y, float radius, Color color) {
	constexpr int SEGMENTS = 48;
	CircleFilled(int(x), int(y), radius + 1.f, SEGMENTS, Color(color.r(), color.g(), color.b(), color.a() / 5));
	CircleFilled(int(x), int(y), radius + 0.5f, SEGMENTS, Color(color.r(), color.g(), color.b(), color.a() / 2));
	CircleFilled(int(x), int(y), radius, SEGMENTS, color);
}

bool Render::Engine::greyscale = false;

Color Render::Engine::Tone(Color color) {
	if (!greyscale)
		return color;
	const int grey = int(color.r() * 0.299f + color.g() * 0.587f + color.b() * 0.114f);
	return Color(grey, grey, grey, color.a());
}

Color Render::Engine::Theme(int alpha) {
	Color c = g_Vars.menu.ascent.ToRegularColor();
	return Color(c.r(), c.g(), c.b(), alpha);
}

float Render::Engine::UiScale() {
	int width, height;
	Interfaces::m_pEngine->GetScreenSize(width, height);
	return std::max(height / 1080.f, 1.f);
}

// the fonts laid out against the screen: made at injection they stayed that size after a resolution change, while
// the indicator panels re-measured the screen every frame, so text and panels drifted apart
void Render::Engine::SyncScreen() {
	int width, height;
	Interfaces::m_pEngine->GetScreenSize(width, height);
	static int builtFor = 0;
	if (height <= 0 || height == builtFor)
		return;
	builtFor = height;
	m_width = width;
	m_height = height;

	const float k = UiScale();
	const auto at = [k](int size) { return std::max(1, int(std::round(size * k))); };
	console = Font(XorStr("Lucida Console"), at(10), FW_DONTCARE, FONTFLAG_DROPSHADOW);
	hud = Font(XorStr("Lucida Console"), at(10), FW_DONTCARE, FONTFLAG_DROPSHADOW);
	cs_large = Font(XorStr("WeaponIcons"), at(22), FW_NORMAL, FONTFLAG_ANTIALIAS | FONTFLAG_DROPSHADOW);
	damage = Font(XorStr("Segoe UI"), at(26), FW_THIN, FONTFLAG_ANTIALIAS | FONTFLAG_DROPSHADOW);
	indi = Font(XorStr("Verdana"), at(26), FW_BOLD, FONTFLAG_ANTIALIAS | FONTFLAG_DROPSHADOW);
	indi_title = Font(XorStr("Calibri"), at(18), FW_BOLD, FONTFLAG_ANTIALIAS | FONTFLAG_DROPSHADOW);
	indi_value = Font(XorStr("Calibri"), at(15), FW_BOLD, FONTFLAG_ANTIALIAS | FONTFLAG_DROPSHADOW);
	indi_desc = Font(XorStr("Calibri"), at(16), FW_NORMAL, FONTFLAG_ANTIALIAS);
	watermark = Font(XorStr("Verdana"), at(12), FW_NORMAL, FONTFLAG_ANTIALIAS | FONTFLAG_DROPSHADOW);
}

Render::Engine::Font Render::Engine::PixelFont(int multiple) {
	multiple = std::max(1, multiple);
	if (smallestPixel)
		return Font(XorStr("Smallest Pixel-7"), 10 * multiple, FW_NORMAL, FONTFLAG_OUTLINE); // a 10 px grid
	return multiple == 1 ? Font(XorStr("Small Fonts"), 8, FW_NORMAL, FONTFLAG_OUTLINE)
		: Font(XorStr("Pixel Operator 8"), 8 * multiple, FW_NORMAL, FONTFLAG_OUTLINE);
}

// Smallest Pixel-7's glyphs stand 7 px in a box twice that tall: step by the glyphs, not the box
int Render::Engine::PixelLine(int multiple, Font& font) {
	return smallestPixel ? 9 * std::max(1, multiple) : font.m_size.m_height - 1;
}

void Render::Engine::ScaleEspFonts(int percent) {
	// the surface keeps every font ever made, so only remake them when the size really changes, and only once it
	// has held for a moment: dragging the slider made nine fonts per step it crossed
	static int applied = 0, waiting = 0;
	static float waitingSince = 0.f;
	percent = std::clamp(percent, 50, 300);
	if (percent == applied)
		return;
	const float now = Interfaces::m_pGlobalVars->realtime;
	if (percent != waiting) {
		waiting = percent;
		waitingSince = now;
	}
	if (applied != 0 && now - waitingSince < 0.3f && now >= waitingSince)
		return;
	applied = percent;

	const auto scaled = [percent](int size) { return std::max(1, size * percent / 100); };
	esp = Font(XorStr("Verdana"), scaled(12), FW_NORMAL, FONTFLAG_ANTIALIAS | FONTFLAG_DROPSHADOW);
	name = Font(XorStr("Segoe UI"), scaled(13), FW_NORMAL, FONTFLAG_ANTIALIAS | FONTFLAG_DROPSHADOW);
	name_bold = Font(XorStr("Segoe UI"), scaled(13), FW_BOLD, FONTFLAG_ANTIALIAS | FONTFLAG_DROPSHADOW);
	// pixel text: Windows swaps Small Fonts for a smooth face above 8 px, so larger sizes use Pixel Operator 8,
	// snapped to a whole multiple of its 8 px grid (the only sizes it stays crisp at)
	const int pixelMultiple = std::max(1, (percent + 50) / 100);
	segoe = PixelFont(pixelMultiple);
	pixel_reg = PixelFont(pixelMultiple);
	pixelLine = PixelLine(pixelMultiple, pixel_reg);
	cs = Font(XorStr("WeaponIcons"), scaled(14), FW_NORMAL, FONTFLAG_ANTIALIAS | FONTFLAG_DROPSHADOW);
	cs_small = Font(XorStr("WeaponIcons"), std::max(1, scaled(14) * 17 / 20), FW_NORMAL, FONTFLAG_ANTIALIAS | FONTFLAG_DROPSHADOW);
	esp_small = Font(XorStr("Verdana"), std::max(1, scaled(12) * 17 / 20), FW_NORMAL, FONTFLAG_ANTIALIAS | FONTFLAG_DROPSHADOW);
}

bool Render::Engine::WorldToScreen(const Vector& world, Vector2D& screen) {
	float w;
	static ptrdiff_t ptrViewMatrix;
	if (!ptrViewMatrix) {
		ptrViewMatrix = static_cast<ptrdiff_t>(Memory::Scan(XorStr("client.dll"), XorStr("0F 10 05 ? ? ? ? 8D 85 ? ? ? ? B9")));
		ptrViewMatrix += 0x3;
		ptrViewMatrix = *reinterpret_cast<uintptr_t*>(ptrViewMatrix);
		ptrViewMatrix += 176;
	}

	const VMatrix& matrix = *(VMatrix*)ptrViewMatrix;

	// check if it's in view first.
	// note - dex; w is below 0 when world position is around -90 / +90 from the player's camera on the y axis.
	w = matrix[3][0] * world.x + matrix[3][1] * world.y + matrix[3][2] * world.z + matrix[3][3];
	if (w < 0.001f)
		return false;

	// calculate x and y.
	screen.x = matrix[0][0] * world.x + matrix[0][1] * world.y + matrix[0][2] * world.z + matrix[0][3];
	screen.y = matrix[1][0] * world.x + matrix[1][1] * world.y + matrix[1][2] * world.z + matrix[1][3];

	screen /= w;

	// calculate screen position. Read the size here, not once at injection: a resolution change or window
	// resize put every ESP box, arrow and indicator in the wrong place
	Interfaces::m_pEngine->GetScreenSize(m_width, m_height);
	screen.x = (m_width / 2) + (screen.x * m_width) / 2;
	screen.y = (m_height / 2) - (screen.y * m_height) / 2;

	return true;
}

void Render::Engine::Line(Vector2D v0, Vector2D v1, Color color) {
	Interfaces::m_pSurface->DrawSetColor(Tone(color));
	Interfaces::m_pSurface->DrawLine(v0.x, v0.y, v1.x, v1.y);
}

void Render::Engine::Polygon(int count, Vertex_t* vertices, const Color& col) {
	static int texture_id;

	if (!Interfaces::m_pSurface->IsTextureIDValid(texture_id))
		texture_id = Interfaces::m_pSurface->CreateNewTextureID();

	const Color toned = Tone(col);
	Interfaces::m_pSurface->DrawSetColor(toned.RGBA[0], toned.RGBA[1], toned.RGBA[2], toned.RGBA[3]);
	Interfaces::m_pSurface->DrawSetTexture(texture_id);
	Interfaces::m_pSurface->DrawTexturedPolygon(count, vertices);
}

void Render::Engine::FilledTriangle(const Vector2D& pos1, const Vector2D& pos2, const Vector2D& pos3, const Color& col) {
	static Vertex_t triangle_vert[3];

	triangle_vert[0].Init(pos1);
	triangle_vert[1].Init(pos2);
	triangle_vert[2].Init(pos3);

	Polygon(3, triangle_vert, col);
}

// one piece of a filled area that fades from its edge (share 1, `col`) in to its middle (share 0, FADE_MIDDLE of it). The
// surface has no colour per corner, so the fade is a texture one pixel high, its alpha growing along it
void Render::Engine::FadedQuad(const Vector2D& innerA, const Vector2D& outerA, const Vector2D& outerB, const Vector2D& innerB, float innerShare, float outerShare, const Color& col) {
	constexpr int WIDTH = 256;
	constexpr float FADE_MIDDLE = 0.12f;
	static const int texture = Interfaces::m_pSurface->CreateNewTextureID(true);
	static int filledFrame = -1; // once a frame: a video change can empty it
	if (std::exchange(filledFrame, Interfaces::m_pGlobalVars->framecount) != Interfaces::m_pGlobalVars->framecount) {
		static unsigned char pixels[WIDTH * 4];
		for (int i = 0; i < WIDTH; ++i) {
			const float share = i / float(WIDTH - 1);
			pixels[i * 4] = pixels[i * 4 + 1] = pixels[i * 4 + 2] = 255;
			pixels[i * 4 + 3] = static_cast<unsigned char>(255.f * (FADE_MIDDLE + (1.f - FADE_MIDDLE) * share * share));
		}
		Interfaces::m_pSurface->DrawSetTextureRGBA(texture, pixels, WIDTH, 1);
	}
	const auto at = [](float share) { return Vector2D((0.5f + share * (WIDTH - 1)) / WIDTH, 0.5f); };
	Vertex_t corners[4] = { { innerA, at(innerShare) }, { outerA, at(outerShare) }, { outerB, at(outerShare) }, { innerB, at(innerShare) } };
	Interfaces::m_pSurface->DrawSetColor(Tone(col));
	Interfaces::m_pSurface->DrawSetTexture(texture);
	Interfaces::m_pSurface->DrawTexturedPolygon(4, corners);
}

void Render::Engine::WorldCircle(Vector origin, float radius, Color color, Color colorFill) {
	std::vector<Vector> Points3D;
	float step = static_cast<float>(M_PI) * 2.0f / 256;

	for (float a = 0; a < (M_PI * 2.0f); a += step) {
		Vector start(radius * cosf(a) + origin.x, radius * sinf(a) + origin.y, origin.z);
		Vector end(radius * cosf(a + step) + origin.x, radius * sinf(a + step) + origin.y, origin.z);

		Vector2D out, out1, pos3d;

		if (Render::Engine::WorldToScreen(end, out1) && Render::Engine::WorldToScreen(start, out)) {
			if (colorFill.a() && Render::Engine::WorldToScreen(origin, pos3d)) {
				FilledTriangle(out, out1, pos3d, colorFill);
			}

			Line(out, out1, color);
		}
	}
}

void Render::Engine::Line(int x0, int y0, int x1, int y1, Color color) {
	Interfaces::m_pSurface->DrawSetColor(Tone(color));
	Interfaces::m_pSurface->DrawLine(x0, y0, x1, y1);
}

void Render::Engine::Rect(int x, int y, int w, int h, Color color) {
	Interfaces::m_pSurface->DrawSetColor(Tone(color));
	Interfaces::m_pSurface->DrawOutlinedRect(x, y, x + w, y + h);
}

void Render::Engine::RectFilled(int x, int y, int w, int h, Color color) {
	Interfaces::m_pSurface->DrawSetColor(Tone(color));
	Interfaces::m_pSurface->DrawFilledRect(x, y, x + w, y + h);
}

void Render::Engine::RectFilled(Vector2D pos, Vector2D size, Color color) {
	Render::Engine::RectFilled(pos.x, pos.y, size.x, size.y, color);
}

void Render::Engine::RectOutlined(int x, int y, int w, int h, Color color, Color color2) {
	Rect(x, y, w, h, color);
	Rect(x - 1, y - 1, w + 2, h + 2, color2);
	Rect(x + 1, y + 1, w - 2, h - 2, color2);
}

// thanks nitro
void Render::Engine::CircleFilled(int x, int y, float radius, int segments, Color color)
{
	static int texture = Interfaces::m_pSurface->CreateNewTextureID(true);

	Interfaces::m_pSurface->DrawSetTextureRGBA(texture, Color::White().RGBA, 1, 1);
	Interfaces::m_pSurface->DrawSetColor(Tone(color));
	Interfaces::m_pSurface->DrawSetTexture(texture);

	std::vector< Vertex_t > vertices{ };

	float step = (M_PI * 2.f) / segments;
	for (float i{ 0.f }; i < (M_PI * 2.f); i += step)
		vertices.emplace_back(Vector2D{ x + (radius * std::cos(i)), y + (radius * std::sin(i)) });

	Interfaces::m_pSurface->DrawTexturedPolygon(vertices.size(), vertices.data());

	Interfaces::m_pSurface->DrawSetColor(Tone(color));
	Interfaces::m_pSurface->DrawOutlinedCircle(x, y, radius, segments);
}

void Render::Engine::Gradient(int x, int y, int w, int h, Color color, Color color2, bool horizontal)
{
	Interfaces::m_pSurface->DrawSetColor(Tone(color));
	Interfaces::m_pSurface->DrawFilledRectFade(x, y, x + w, y + h, color.a(), color.a(), horizontal);

	Interfaces::m_pSurface->DrawSetColor(Tone(color2));
	Interfaces::m_pSurface->DrawFilledRectFade(x, y, x + w, y + h, color2.a(), color2.a(), horizontal);
}

#pragma endregion

Vector2D Render::GetScreenSize() {
	Interfaces::m_pEngine->GetScreenSize(Render::Engine::m_width, Render::Engine::m_height);
	return Vector2D(Render::Engine::m_width, Render::Engine::m_height);
}