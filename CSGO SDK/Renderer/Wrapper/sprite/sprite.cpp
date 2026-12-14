#include "sprite.h"
#include "../../../SDK/Valve/vector2d.hpp"
#include "../../../SDK/CColor.hpp"

namespace Render { namespace DirectX { extern float scale; } }

void c_sprite::invalidate() {
	this->texture->Release();
	delete this->texture;
	this->sprite->Release();
	delete this->sprite;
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