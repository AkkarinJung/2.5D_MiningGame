// Spinner.cpp (see Spinner.h)

#include "main.h"
#include "renderer.h"
#include "Spinner.h"

void Spinner::Init(float x, float y, float Width, float Height, const WCHAR* TextureName)
{
    m_Layer = 4;

    VERTEX_3D vertex[4];
    const float px[4] = { x, x + Width, x, x + Width };
    const float py[4] = { y, y, y + Height, y + Height };
    const float u[4] = { 0.0f, 1.0f, 0.0f, 1.0f };
    const float v[4] = { 0.0f, 0.0f, 1.0f, 1.0f };
    for (int i = 0; i < 4; i++)
    {
        vertex[i].Position = XMFLOAT3(px[i], py[i], 0.0f);
        vertex[i].Normal = XMFLOAT3(0.0f, 0.0f, 0.0f);
        vertex[i].Diffuse = XMFLOAT4(1.0f, 1.0f, 1.0f, 1.0f);
        vertex[i].TexCoord = XMFLOAT2(u[i], v[i]);
    }

    D3D11_BUFFER_DESC bd{};
    bd.Usage = D3D11_USAGE_DEFAULT;
    bd.ByteWidth = sizeof(VERTEX_3D) * 4;
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA sd{};
    sd.pSysMem = vertex;
    Renderer::GetDevice()->CreateBuffer(&bd, &sd, &m_VertexBuffer);

    Renderer::CreateVertexShader(&m_VertexShader, &m_VertexLayout, "shader\\unlitTextureVS.cso");
    Renderer::CreatePixelShader(&m_PixelShader, "shader\\unlitTexturePS.cso");

    TexMetadata metadata;
    ScratchImage image;
    if (SUCCEEDED(LoadFromWICFile(TextureName, WIC_FLAGS_NONE, &metadata, image)))
        CreateShaderResourceView(Renderer::GetDevice(), image.GetImages(),
            image.GetImageCount(), metadata, &m_Texture);
    // No texture: the quad is drawn untextured (a white square still shows it is working)
}

void Spinner::Uninit()
{
    if (m_Texture) { m_Texture->Release(); m_Texture = nullptr; }
    if (m_VertexBuffer) { m_VertexBuffer->Release(); m_VertexBuffer = nullptr; }
    if (m_VertexLayout) { m_VertexLayout->Release(); m_VertexLayout = nullptr; }
    if (m_VertexShader) { m_VertexShader->Release(); m_VertexShader = nullptr; }
    if (m_PixelShader) { m_PixelShader->Release(); m_PixelShader = nullptr; }
    GameObject::Uninit();
}

void Spinner::Update()
{
    const float dt = 1.0f / 60.0f;
    // Rotation is blended between updates (GameObject), so it stays smooth at any frame rate.
    // Kept in -pi..pi so that blend never takes the long way round.
    m_Rotation.z += XM_2PI * m_Speed * dt;
    if (m_Rotation.z > XM_PI)
        m_Rotation.z -= XM_2PI;
    GameObject::Update();
}

void Spinner::Draw()
{
    ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
    ctx->IASetInputLayout(m_VertexLayout);
    ctx->VSSetShader(m_VertexShader, NULL, 0);
    ctx->PSSetShader(m_PixelShader, NULL, 0);

    Renderer::SetWorldViewProjection2D();
    Renderer::SetWorldMatrix(GetMatrx());       // rotate about the centre, then move to m_Position

    MATERIAL material{};
    material.Diffuse = { 1.0f, 1.0f, 1.0f, m_Alpha };
    material.TextureEnable = m_Texture != nullptr;
    Renderer::SetMaterial(material);
    ctx->PSSetShaderResources(0, 1, &m_Texture);

    UINT stride = sizeof(VERTEX_3D);
    UINT offset = 0;
    ctx->IASetVertexBuffers(0, 1, &m_VertexBuffer, &stride, &offset);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    ctx->Draw(4, 0);
}
