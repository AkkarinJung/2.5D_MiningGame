#pragma once
// Spinner: a textured 2D quad that turns around its own centre (the loading-screen icon).
// Init takes the quad relative to that centre, e.g. (-100, -100, 200, 200) for a 200 px icon
// centred on SetPosition. Drawn in screen pixels on layer 4, like Polygon2D.
#include "GameObject.h"

class Spinner : public GameObject
{
private:
    ID3D11Buffer* m_VertexBuffer = nullptr;
    ID3D11InputLayout* m_VertexLayout = nullptr;
    ID3D11VertexShader* m_VertexShader = nullptr;
    ID3D11PixelShader* m_PixelShader = nullptr;
    ID3D11ShaderResourceView* m_Texture = nullptr;

    float m_Speed = 1.2f;       // turns per second
    float m_Alpha = 1.0f;

public:
    void Init() override {}
    void Init(float x, float y, float Width, float Height, const WCHAR* TextureName);
    void Uninit() override;
    void Update() override;
    void Draw() override;

    void SetSpeed(float turnsPerSecond) { m_Speed = turnsPerSecond; }
    void SetAlpha(float alpha) { m_Alpha = alpha; }
};
