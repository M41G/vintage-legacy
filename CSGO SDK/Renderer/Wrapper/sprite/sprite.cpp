#include "sprite.h"
#include "../../../SDK/Valve/vector2d.hpp"
#include "../../../SDK/CColor.hpp"

namespace Render { namespace DirectX { extern float scale; } }

void c_sprite::invalidate() {
	// Release frees D3D objects; deleting them afterwards freed them a second time (heap corruption on every
	// device reset). Null-safe: a sprite that was never set up has nothing to release
	if (this->texture) {
		this->texture->Release();
		this->texture = nullptr;
	}
	if (this->sprite) {
		this->sprite->Release();
		this->sprite = nullptr;
	}
}

void c_sprite::Draw(Vector2D pos, Color c) {
	sprite->Begin(D3DXSPRITE_ALPHABLEND);

	D3DXVECTOR3 position;

	position.x = pos.x * Render::DirectX::scale;
	position.y = pos.y * Render::DirectX::scale;
	position.z = 0.01f;

	D3DXVECTOR3 scaling(Render::DirectX::scale, Render::DirectX::scale, 1.f);
	D3DXVECTOR3 spriteCentre(100, 100, 0);
	D3DXMATRIX matrix;

	D3DXMatrixTransformation(&matrix, NULL, 0, &scaling, &spriteCentre, NULL, &position);

	sprite->SetTransform(&matrix);

	sprite->Draw(texture, NULL, NULL, NULL, c.ToARGB());

	sprite->End();
}