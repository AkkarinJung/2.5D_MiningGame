#pragma once

struct VERTEX_3D
{
	XMFLOAT3 Position;
	XMFLOAT3 Normal;
	XMFLOAT4 Diffuse;
	XMFLOAT2 TexCoord;
};



struct MATERIAL
{
	XMFLOAT4	Ambient;
	XMFLOAT4	Diffuse;
	XMFLOAT4	Specular;
	XMFLOAT4	Emission;
	float		Shininess;
	BOOL		TextureEnable;
	float		Dummy[2];
};



struct LIGHT
{
	BOOL		Enable;
	BOOL		Dummy[3];
	XMFLOAT4	Direction;
	XMFLOAT4	Diffuse;
	XMFLOAT4	Ambient;
};



class Renderer
{
private:

	static D3D_FEATURE_LEVEL       m_FeatureLevel;

	static ID3D11Device*           m_Device;
	static ID3D11DeviceContext*    m_DeviceContext;
	static IDXGISwapChain*         m_SwapChain;
	static ID3D11RenderTargetView* m_RenderTargetView;
	static ID3D11DepthStencilView* m_DepthStencilView;
	static ID3D11ShaderResourceView* m_DepthSRV;

	static ID3D11Buffer*			m_WorldBuffer;
	static ID3D11Buffer*			m_ViewBuffer;
	static ID3D11Buffer*			m_ProjectionBuffer;
	static ID3D11Buffer*			m_MaterialBuffer;
	static ID3D11Buffer*			m_LightBuffer;
	static ID3D11Buffer*			m_CameraBuffer;



	static ID3D11DepthStencilState* m_DepthStateEnable;
	static ID3D11DepthStencilState* m_DepthStateDisable;

	static ID3D11BlendState*		m_BlendState;
	static ID3D11BlendState*		m_BlendStateAdd;
	static ID3D11BlendState*		m_BlendStateATC;

	static float m_ClearColor[4];

	static void CreateTargets(int width, int height);   // back buffer view, depth buffer, viewport

public:
	static void Init();
	// Screen: the window's client size changed. Rebuilds the back buffer, depth buffer and
	// viewport at the new size (call between frames, never while drawing).
	static void Resize(int width, int height);
	static void Uninit();
	static void Begin();
	static void End();

	static void SetDepthEnable(bool Enable);
	static void SetATCEnable(bool Enable);
	static void SetAddBlendEnable(bool Enable);
	static void SetWorldViewProjection2D();
	static void SetWorldMatrix(XMMATRIX WorldMatrix);
	static void SetViewMatrix(XMMATRIX ViewMatrix);
	static void SetProjectionMatrix(XMMATRIX ProjectionMatrix);
	static void SetMaterial(MATERIAL Material);
	static void SetLight(LIGHT Light);
	static void SetCameraPosition(Vector3 camera);

	static ID3D11Device* GetDevice( void ){ return m_Device; }
	static ID3D11DeviceContext* GetDeviceContext( void ){ return m_DeviceContext; }
	// P5 PostFX: the swap chain's back buffer and the shared depth buffer
	static ID3D11RenderTargetView* GetBackBuffer() { return m_RenderTargetView; }
	static ID3D11DepthStencilView* GetDepthView() { return m_DepthStencilView; }
	// the same depth buffer as a texture (R24 depth), for PostFX's outline pass; never bound while it
	// is the depth target
	static ID3D11ShaderResourceView* GetDepthTexture() { return m_DepthSRV; }



	static void CreateVertexShader(ID3D11VertexShader** VertexShader, ID3D11InputLayout** VertexLayout, const char* FileName);
	static void CreatePixelShader(ID3D11PixelShader** PixelShader, const char* FileName);

	static float* GetClearColor() { return m_ClearColor; }

	// Triangle view (F1): the 3D scene as wireframe, to see the triangles. Manager::Draw calls
	// BeginScenePass after the shadow maps and EndScenePass before post FX, so shadows, post FX,
	// 2D and the UI stay solid. Code that sets its own rasterizer state in the scene passes it
	// through Raster(), which gives the wireframe twin while the triangle view is on.
	static void SetWireframe(bool on);
	static bool GetWireframe();
	static ID3D11RasterizerState* Raster(ID3D11RasterizerState* state);
	static void BeginScenePass();
	static void EndScenePass();
};
