#include "main.h"
#include "renderer.h"
#include "Culling.h"
#include "FrameRate.h"
#include "PostFX.h"
#include <io.h>
#include <dxgi1_5.h>
#include <dxgidebug.h>
#pragma comment(lib, "dxgi.lib")

// Swap chain (flip model): Windows shows our back buffer directly instead of copying it into the
// desktop compositor's image every frame. Needs 2+ buffers. ALLOW_TEARING lets VSync off really
// run uncapped in a window (Windows 10 with a recent driver); g_SwapFlags must be passed again to
// ResizeBuffers, and Present uses DXGI_PRESENT_ALLOW_TEARING only when VSync is off.
static UINT g_SwapFlags = 0;
static bool g_AllowTearing = false;


D3D_FEATURE_LEVEL       Renderer::m_FeatureLevel = D3D_FEATURE_LEVEL_11_0;

ID3D11Device*           Renderer::m_Device{};
ID3D11DeviceContext*    Renderer::m_DeviceContext{};
IDXGISwapChain*         Renderer::m_SwapChain{};
ID3D11RenderTargetView* Renderer::m_RenderTargetView{};
ID3D11DepthStencilView* Renderer::m_DepthStencilView{};
ID3D11ShaderResourceView* Renderer::m_DepthSRV{};

ID3D11Buffer*			Renderer::m_WorldBuffer{};
ID3D11Buffer*			Renderer::m_ViewBuffer{};
ID3D11Buffer*			Renderer::m_ProjectionBuffer{};
ID3D11Buffer*			Renderer::m_MaterialBuffer{};
ID3D11Buffer*			Renderer::m_LightBuffer{};
ID3D11Buffer*			Renderer::m_CameraBuffer{};

// Kept so Uninit can release them (the template created them as locals and leaked them)
static ID3D11RasterizerState* g_DefaultRasterizer = nullptr;

// Triangle view (F1 -> GPU stats): the 3D scene drawn as wireframe. Every rasterizer state used
// in the scene pass gets a wireframe twin with the same culling, made on first use and found
// again by its description (not its pointer: a released state's address can be reused).
static bool g_Wireframe = false;        // the F1 checkbox
static bool g_WireActive = false;       // inside the scene pass with the triangle view on
struct WireTwin { D3D11_RASTERIZER_DESC desc; ID3D11RasterizerState* wire; };
static WireTwin g_WireTwins[16];
static int g_WireTwinCount = 0;
static ID3D11SamplerState*    g_DefaultSampler = nullptr;
static ID3D11SamplerState*    g_Slot2Sampler = nullptr;   // s2 placeholder until TileMap binds its fog sampler

ID3D11DepthStencilState* Renderer::m_DepthStateEnable{};
ID3D11DepthStencilState* Renderer::m_DepthStateDisable{};


ID3D11BlendState*		Renderer::m_BlendState{};
ID3D11BlendState*		Renderer::m_BlendStateAdd{};
ID3D11BlendState*		Renderer::m_BlendStateATC{};

float Renderer::m_ClearColor[4] = { 0.04f, 0.03f, 0.03f, 1.0f };


void Renderer::Init()
{
	HRESULT hr = S_OK;




	// デバイス、スワップチェーン作成
	DXGI_SWAP_CHAIN_DESC swapChainDesc{};
	swapChainDesc.BufferCount = 2;			// flip model: one on screen, one being drawn
	swapChainDesc.BufferDesc.Width = SCREEN_WIDTH;
	swapChainDesc.BufferDesc.Height = SCREEN_HEIGHT;
	swapChainDesc.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
	swapChainDesc.BufferDesc.RefreshRate.Numerator = 60;
	swapChainDesc.BufferDesc.RefreshRate.Denominator = 1;
	swapChainDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
	swapChainDesc.OutputWindow = GetWindow();
	swapChainDesc.SampleDesc.Count = 1;
	swapChainDesc.SampleDesc.Quality = 0;
	swapChainDesc.Windowed = TRUE;

	// Tearing support (for VSync off in a window with the flip model)
	{
		IDXGIFactory1* factory1 = nullptr;
		if (SUCCEEDED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), (void**)&factory1)))
		{
			IDXGIFactory5* factory5 = nullptr;
			if (SUCCEEDED(factory1->QueryInterface(__uuidof(IDXGIFactory5), (void**)&factory5)))
			{
				BOOL tearing = FALSE;
				if (SUCCEEDED(factory5->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &tearing, sizeof(tearing))))
					g_AllowTearing = tearing == TRUE;
				factory5->Release();
			}
			factory1->Release();
		}
	}

	UINT flags = 0;
#ifdef _DEBUG
	flags |= D3D11_CREATE_DEVICE_DEBUG;   // needs Windows "Graphics Tools" (Optional features)
#endif
	// Flip discard (Windows 10), then flip sequential (Windows 8), then the old copy (blt) model
	struct SwapTry { DXGI_SWAP_EFFECT effect; UINT buffers; bool tearing; };
	const SwapTry tries[] =
	{
		{ DXGI_SWAP_EFFECT_FLIP_DISCARD, 2, g_AllowTearing },
		{ DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL, 2, false },
		{ DXGI_SWAP_EFFECT_DISCARD, 1, false },
	};
	hr = E_FAIL;
	for (const SwapTry& t : tries)
	{
		swapChainDesc.SwapEffect = t.effect;
		swapChainDesc.BufferCount = t.buffers;
		swapChainDesc.Flags = t.tearing ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0;
		hr = D3D11CreateDeviceAndSwapChain(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, flags,
			NULL, 0, D3D11_SDK_VERSION, &swapChainDesc,
			&m_SwapChain, &m_Device, &m_FeatureLevel, &m_DeviceContext);
		if (FAILED(hr) && flags != 0)
		{
			OutputDebugStringA("D3D11 debug layer missing: install Graphics Tools\n");
			flags = 0;
			hr = D3D11CreateDeviceAndSwapChain(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, flags,
				NULL, 0, D3D11_SDK_VERSION, &swapChainDesc,
				&m_SwapChain, &m_Device, &m_FeatureLevel, &m_DeviceContext);
		}
		if (SUCCEEDED(hr))
		{
			g_SwapFlags = swapChainDesc.Flags;
			g_AllowTearing = t.tearing;
			OutputDebugStringA(t.effect == DXGI_SWAP_EFFECT_FLIP_DISCARD ? "Swap chain: flip discard\n"
				: t.effect == DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL ? "Swap chain: flip sequential\n" : "Swap chain: legacy blt\n");
			break;
		}
	}
	assert(SUCCEEDED(hr));

	// The game has its own borderless fullscreen (Screen); DXGI's Alt+Enter exclusive mode would
	// fight it (and tearing presents are not allowed there)
	{
		IDXGIFactory* factory = nullptr;
		if (SUCCEEDED(m_SwapChain->GetParent(__uuidof(IDXGIFactory), (void**)&factory)))
		{
			factory->MakeWindowAssociation(GetWindow(), DXGI_MWA_NO_ALT_ENTER);
			factory->Release();
		}
	}


	// Back buffer view, depth buffer and viewport at the window's size (Resize rebuilds them)
	CreateTargets(SCREEN_WIDTH, SCREEN_HEIGHT);



	// ラスタライザステート設定
	D3D11_RASTERIZER_DESC rasterizerDesc{};
	rasterizerDesc.FillMode = D3D11_FILL_SOLID; 
	rasterizerDesc.CullMode = D3D11_CULL_BACK; 
	rasterizerDesc.DepthClipEnable = TRUE; 
	rasterizerDesc.MultisampleEnable = FALSE; 

	ID3D11RasterizerState *rs;
	m_Device->CreateRasterizerState( &rasterizerDesc, &rs );

	m_DeviceContext->RSSetState( rs );
	g_DefaultRasterizer = rs;




	// ブレンドステート設定
	D3D11_BLEND_DESC blendDesc{};
	blendDesc.AlphaToCoverageEnable = FALSE;
	blendDesc.IndependentBlendEnable = FALSE;
	blendDesc.RenderTarget[0].BlendEnable = TRUE;
	blendDesc.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
	blendDesc.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
	blendDesc.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
	blendDesc.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
	blendDesc.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ZERO;
	blendDesc.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
	blendDesc.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;

	m_Device->CreateBlendState( &blendDesc, &m_BlendState );

	blendDesc.RenderTarget[0].DestBlend = D3D11_BLEND_ONE;
	m_Device->CreateBlendState(&blendDesc, &m_BlendStateAdd);

	blendDesc.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
	blendDesc.AlphaToCoverageEnable = TRUE;
	m_Device->CreateBlendState( &blendDesc, &m_BlendStateATC );

	float blendFactor[4] = {0.0f, 0.0f, 0.0f, 0.0f};
	m_DeviceContext->OMSetBlendState(m_BlendState, blendFactor, 0xffffffff );





	// デプスステンシルステート設定
	D3D11_DEPTH_STENCIL_DESC depthStencilDesc{};
	depthStencilDesc.DepthEnable = TRUE;
	depthStencilDesc.DepthWriteMask	= D3D11_DEPTH_WRITE_MASK_ALL;
	depthStencilDesc.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
	depthStencilDesc.StencilEnable = FALSE;

	m_Device->CreateDepthStencilState( &depthStencilDesc, &m_DepthStateEnable );//深度有効ステート

	//depthStencilDesc.DepthEnable = FALSE;
	depthStencilDesc.DepthWriteMask	= D3D11_DEPTH_WRITE_MASK_ZERO;
	m_Device->CreateDepthStencilState( &depthStencilDesc, &m_DepthStateDisable );//深度無効ステート

	m_DeviceContext->OMSetDepthStencilState( m_DepthStateEnable, NULL );




	// サンプラーステート設定
	D3D11_SAMPLER_DESC samplerDesc{};
	samplerDesc.Filter = D3D11_FILTER_ANISOTROPIC;
	samplerDesc.AddressU = D3D11_TEXTURE_ADDRESS_WRAP;
	samplerDesc.AddressV = D3D11_TEXTURE_ADDRESS_WRAP;
	samplerDesc.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
	samplerDesc.MaxAnisotropy = 4;
	samplerDesc.MaxLOD = D3D11_FLOAT32_MAX;

	ID3D11SamplerState* samplerState{};
	m_Device->CreateSamplerState( &samplerDesc, &samplerState );

	m_DeviceContext->PSSetSamplers( 0, 1, &samplerState );
	g_DefaultSampler = samplerState;

	// s2 is the fog-of-war sampler in pointLitPS. Only TileMap binds it, so scenes without a map
	// (title, class select) drew with s2 empty and the debug layer warned on every draw call.
	// Bind a matching sampler (linear, clamp) here so the slot is never empty; TileMap::BindFog
	// replaces it with its own in the dungeon.
	{
		D3D11_SAMPLER_DESC sd{};
		sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
		sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
		sd.MaxLOD = D3D11_FLOAT32_MAX;
		m_Device->CreateSamplerState( &sd, &g_Slot2Sampler );
		m_DeviceContext->PSSetSamplers( 2, 1, &g_Slot2Sampler );
	}



	// 定数バッファ生成
	D3D11_BUFFER_DESC bufferDesc{};
	bufferDesc.ByteWidth = sizeof(XMFLOAT4X4);
	bufferDesc.Usage = D3D11_USAGE_DEFAULT;
	bufferDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
	bufferDesc.CPUAccessFlags = 0;
	bufferDesc.MiscFlags = 0;
	bufferDesc.StructureByteStride = sizeof(float);

	m_Device->CreateBuffer( &bufferDesc, NULL, &m_WorldBuffer );
	m_DeviceContext->VSSetConstantBuffers( 0, 1, &m_WorldBuffer);

	m_Device->CreateBuffer( &bufferDesc, NULL, &m_ViewBuffer );
	m_DeviceContext->VSSetConstantBuffers( 1, 1, &m_ViewBuffer );

	m_Device->CreateBuffer( &bufferDesc, NULL, &m_ProjectionBuffer );
	m_DeviceContext->VSSetConstantBuffers( 2, 1, &m_ProjectionBuffer );


	bufferDesc.ByteWidth = sizeof(MATERIAL);

	m_Device->CreateBuffer( &bufferDesc, NULL, &m_MaterialBuffer );
	m_DeviceContext->VSSetConstantBuffers( 3, 1, &m_MaterialBuffer );
	m_DeviceContext->PSSetConstantBuffers( 3, 1, &m_MaterialBuffer );


	bufferDesc.ByteWidth = sizeof(LIGHT);

	m_Device->CreateBuffer( &bufferDesc, NULL, &m_LightBuffer );
	m_DeviceContext->VSSetConstantBuffers( 4, 1, &m_LightBuffer );
	m_DeviceContext->PSSetConstantBuffers( 4, 1, &m_LightBuffer );

	bufferDesc.ByteWidth = sizeof(XMFLOAT4);

	m_Device->CreateBuffer(&bufferDesc, NULL, &m_CameraBuffer);
	m_DeviceContext->VSSetConstantBuffers(5, 1, &m_CameraBuffer);
	m_DeviceContext->PSSetConstantBuffers(5, 1, &m_CameraBuffer);



	// ライト初期化
	LIGHT light{};
	light.Enable = true;
	light.Direction = XMFLOAT4(0.5f, -1.0f, 1.0f, 0.0f);
	light.Ambient = XMFLOAT4(0.5f, 0.5f, 0.5f, 1.0f);
	light.Diffuse = XMFLOAT4(1.5f, 1.5f, 1.5f, 1.0f);
	SetLight(light);



	// マテリアル初期化
	MATERIAL material{};
	material.Diffuse = XMFLOAT4(1.0f, 1.0f, 1.0f, 1.0f);
	material.Ambient = XMFLOAT4(1.0f, 1.0f, 1.0f, 1.0f);
	SetMaterial(material);




}



void Renderer::Uninit()
{

	m_WorldBuffer->Release();
	m_ViewBuffer->Release();
	m_ProjectionBuffer->Release();
	m_LightBuffer->Release();
	m_MaterialBuffer->Release();
	if (m_CameraBuffer) m_CameraBuffer->Release();

	// Everything else Init created (the D3D debug layer listed them as live objects at exit)
	if (m_BlendState) m_BlendState->Release();
	if (m_BlendStateAdd) m_BlendStateAdd->Release();
	if (m_BlendStateATC) m_BlendStateATC->Release();
	if (m_DepthStateEnable) m_DepthStateEnable->Release();
	if (m_DepthStateDisable) m_DepthStateDisable->Release();
	if (g_DefaultRasterizer) { g_DefaultRasterizer->Release(); g_DefaultRasterizer = nullptr; }
	for (int i = 0; i < g_WireTwinCount; i++)
		if (g_WireTwins[i].wire) g_WireTwins[i].wire->Release();
	g_WireTwinCount = 0;
	if (g_DefaultSampler) { g_DefaultSampler->Release(); g_DefaultSampler = nullptr; }
	if (g_Slot2Sampler) { g_Slot2Sampler->Release(); g_Slot2Sampler = nullptr; }

	m_DeviceContext->ClearState();
	m_DeviceContext->Flush();
	PostFX::ReleaseTargets();
	if (m_DepthStencilView) m_DepthStencilView->Release();
	if (m_DepthSRV) { m_DepthSRV->Release(); m_DepthSRV = nullptr; }
	m_RenderTargetView->Release();
	m_SwapChain->Release();
	m_DeviceContext->Release();

	m_Device->Release();

#ifdef _DEBUG
	// Debug builds: list anything still alive, with its type (Texture2D, Buffer, ...), in the
	// Output window. Asked after the device is released, so a clean exit prints nothing (asking
	// the device itself always listed the device, which we were still holding, as "live").
	// Loaded by name: no extra library to link (DXGI_DEBUG_ALL is spelled out for the same reason)
	typedef HRESULT(WINAPI* GetDebugFn)(UINT, REFIID, void**);
	if (HMODULE dxgi = GetModuleHandleW(L"dxgi.dll"))
	{
		if (GetDebugFn getDebug = (GetDebugFn)GetProcAddress(dxgi, "DXGIGetDebugInterface1"))
		{
			IDXGIDebug* debug = nullptr;
			if (SUCCEEDED(getDebug(0, __uuidof(IDXGIDebug), (void**)&debug)))
			{
				static const GUID kDebugAll = { 0xe48ae283, 0xda80, 0x490b, { 0x87, 0xe6, 0x43, 0xe9, 0xa9, 0xcf, 0xda, 0x08 } };
				debug->ReportLiveObjects(kDebugAll, DXGI_DEBUG_RLO_FLAGS(DXGI_DEBUG_RLO_DETAIL | DXGI_DEBUG_RLO_IGNORE_INTERNAL));
				debug->Release();
			}
		}
	}
#endif

}




void Renderer::CreateTargets(int width, int height)
{
	// レンダーターゲットビュー作成
	ID3D11Texture2D* renderTarget{};
	m_SwapChain->GetBuffer( 0, __uuidof( ID3D11Texture2D ), ( LPVOID* )&renderTarget );
	m_Device->CreateRenderTargetView( renderTarget, NULL, &m_RenderTargetView );
	renderTarget->Release();

	// デプスステンシルバッファ作成
	ID3D11Texture2D* depthStencile{};
	D3D11_TEXTURE2D_DESC textureDesc{};
	textureDesc.Width = (UINT)width;
	textureDesc.Height = (UINT)height;
	textureDesc.MipLevels = 1;
	textureDesc.ArraySize = 1;
	// P5: + stencil (the player silhouette behind walls). Typeless, so it can also be read as a texture
	// (the screen-space outline in PostFX): D24S8 as the depth target, R24 depth as the texture.
	textureDesc.Format = DXGI_FORMAT_R24G8_TYPELESS;
	textureDesc.SampleDesc.Count = 1;
	textureDesc.SampleDesc.Quality = 0;
	textureDesc.Usage = D3D11_USAGE_DEFAULT;
	textureDesc.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;
	textureDesc.CPUAccessFlags = 0;
	textureDesc.MiscFlags = 0;
	m_Device->CreateTexture2D(&textureDesc, NULL, &depthStencile);

	// デプスステンシルビュー作成
	D3D11_DEPTH_STENCIL_VIEW_DESC depthStencilViewDesc{};
	depthStencilViewDesc.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
	depthStencilViewDesc.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
	depthStencilViewDesc.Flags = 0;
	m_Device->CreateDepthStencilView(depthStencile, &depthStencilViewDesc, &m_DepthStencilView);
	D3D11_SHADER_RESOURCE_VIEW_DESC depthTextureDesc{};
	depthTextureDesc.Format = DXGI_FORMAT_R24_UNORM_X8_TYPELESS;
	depthTextureDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
	depthTextureDesc.Texture2D.MipLevels = 1;
	m_Device->CreateShaderResourceView(depthStencile, &depthTextureDesc, &m_DepthSRV);
	depthStencile->Release();

	m_DeviceContext->OMSetRenderTargets(1, &m_RenderTargetView, m_DepthStencilView);

	// ビューポート設定
	D3D11_VIEWPORT viewport;
	viewport.Width = (FLOAT)width;
	viewport.Height = (FLOAT)height;
	viewport.MinDepth = 0.0f;
	viewport.MaxDepth = 1.0f;
	viewport.TopLeftX = 0;
	viewport.TopLeftY = 0;
	m_DeviceContext->RSSetViewports( 1, &viewport );

	PostFX::CreateTargets(width, height);   // P5: the HDR scene texture and bloom chain, same size
}

void Renderer::Resize(int width, int height)
{
	if (!m_SwapChain || width <= 0 || height <= 0)
		return;
	// Nothing may still hold the old back buffer when it is resized
	m_DeviceContext->OMSetRenderTargets(0, nullptr, nullptr);
	if (m_RenderTargetView) { m_RenderTargetView->Release(); m_RenderTargetView = nullptr; }
	if (m_DepthStencilView) { m_DepthStencilView->Release(); m_DepthStencilView = nullptr; }
	if (m_DepthSRV) { m_DepthSRV->Release(); m_DepthSRV = nullptr; }
	m_DeviceContext->Flush();

	HRESULT hr = m_SwapChain->ResizeBuffers(0, (UINT)width, (UINT)height, DXGI_FORMAT_UNKNOWN, g_SwapFlags);
	assert(SUCCEEDED(hr));
	CreateTargets(width, height);
}


void Renderer::Begin()
{
	Culling::BeginFrame();              // last frame's culling numbers for F1
	m_DeviceContext->ClearRenderTargetView(m_RenderTargetView, m_ClearColor);
	m_DeviceContext->ClearDepthStencilView( m_DepthStencilView, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);
	// P5: the 3D scene draws into the HDR texture; PostFX::Apply puts it on the back buffer
	ID3D11RenderTargetView* target = PostFX::Active() ? PostFX::SceneTarget() : m_RenderTargetView;
	if (target != m_RenderTargetView)
		m_DeviceContext->ClearRenderTargetView(target, m_ClearColor);
	m_DeviceContext->OMSetRenderTargets(1, &target, m_DepthStencilView);
}



void Renderer::SetWireframe(bool on) { g_Wireframe = on; }
bool Renderer::GetWireframe() { return g_Wireframe; }

ID3D11RasterizerState* Renderer::Raster(ID3D11RasterizerState* state)
{
	if (!g_WireActive || state == nullptr)
		return state;
	D3D11_RASTERIZER_DESC desc;
	state->GetDesc(&desc);
	desc.FillMode = D3D11_FILL_WIREFRAME;
	for (int i = 0; i < g_WireTwinCount; i++)
		if (memcmp(&g_WireTwins[i].desc, &desc, sizeof(desc)) == 0)
			return g_WireTwins[i].wire;
	if (g_WireTwinCount == 16)
		return state;               // full (never expected): draw this piece solid
	ID3D11RasterizerState* wire = nullptr;
	if (FAILED(m_Device->CreateRasterizerState(&desc, &wire)))
		return state;
	g_WireTwins[g_WireTwinCount++] = { desc, wire };
	return wire;
}

void Renderer::BeginScenePass()
{
	g_WireActive = g_Wireframe;
	m_DeviceContext->RSSetState(Raster(g_DefaultRasterizer));
}

void Renderer::EndScenePass()
{
	g_WireActive = false;
	m_DeviceContext->RSSetState(g_DefaultRasterizer);
}


void Renderer::End()
{
	// VSync waits for the monitor's refresh; without it frames go out as soon as they are drawn
	// (flip model + tearing: VSync off really runs uncapped in a window)
	const bool vsync = FrameRate::GetSettings().vsync;
	m_SwapChain->Present(vsync ? 1 : 0, (!vsync && g_AllowTearing) ? DXGI_PRESENT_ALLOW_TEARING : 0);
}




void Renderer::SetDepthEnable( bool Enable )
{
	if( Enable )
		m_DeviceContext->OMSetDepthStencilState( m_DepthStateEnable, NULL );
	else
		m_DeviceContext->OMSetDepthStencilState( m_DepthStateDisable, NULL );

}

void Renderer::SetAddBlendEnable(bool Enable)
{
	float blendFactor[4] = { 0.0f, 0.0f, 0.0f, 0.0f };

	if (Enable)
		m_DeviceContext->OMSetBlendState(m_BlendStateAdd, blendFactor, 0xffffffff);
	else
		m_DeviceContext->OMSetBlendState(m_BlendState, blendFactor, 0xffffffff);

}

void Renderer::SetATCEnable( bool Enable )
{
	float blendFactor[4] = { 0.0f, 0.0f, 0.0f, 0.0f };

	if (Enable)
		m_DeviceContext->OMSetBlendState(m_BlendStateATC, blendFactor, 0xffffffff);
	else
		m_DeviceContext->OMSetBlendState(m_BlendState, blendFactor, 0xffffffff);

}

void Renderer::SetWorldViewProjection2D()
{
	SetWorldMatrix(XMMatrixIdentity());
	SetViewMatrix(XMMatrixIdentity());

	XMMATRIX projection;
	projection = XMMatrixOrthographicOffCenterLH(0.0f, SCREEN_WIDTH, SCREEN_HEIGHT, 0.0f, 0.0f, 1.0f);
	SetProjectionMatrix(projection);
}


void Renderer::SetWorldMatrix(XMMATRIX WorldMatrix)
{
	XMFLOAT4X4 worldf;
	XMStoreFloat4x4(&worldf, XMMatrixTranspose(WorldMatrix));
	m_DeviceContext->UpdateSubresource(m_WorldBuffer, 0, NULL, &worldf, 0, 0);
}

void Renderer::SetViewMatrix(XMMATRIX ViewMatrix)
{
	Culling::SetView(ViewMatrix);       // the frustum follows every pass (camera, moon, lamp faces)
	XMFLOAT4X4 viewf;
	XMStoreFloat4x4(&viewf, XMMatrixTranspose(ViewMatrix));
	m_DeviceContext->UpdateSubresource(m_ViewBuffer, 0, NULL, &viewf, 0, 0);
}

void Renderer::SetProjectionMatrix(XMMATRIX ProjectionMatrix)
{
	Culling::SetProjection(ProjectionMatrix);
	XMFLOAT4X4 projectionf;
	XMStoreFloat4x4(&projectionf, XMMatrixTranspose(ProjectionMatrix));
	m_DeviceContext->UpdateSubresource(m_ProjectionBuffer, 0, NULL, &projectionf, 0, 0);

}



void Renderer::SetMaterial( MATERIAL Material )
{
	m_DeviceContext->UpdateSubresource( m_MaterialBuffer, 0, NULL, &Material, 0, 0 );
}

void Renderer::SetLight( LIGHT Light )
{
	m_DeviceContext->UpdateSubresource(m_LightBuffer, 0, NULL, &Light, 0, 0);
}

void Renderer::SetCameraPosition(Vector3 CameraPosition)
{
	XMFLOAT4 cameraPos;
	cameraPos.x = CameraPosition.x;
	cameraPos.y = CameraPosition.y;
	cameraPos.z = CameraPosition.z;
	cameraPos.w = 1.0f;

	m_DeviceContext->UpdateSubresource(m_CameraBuffer, 0, NULL, &cameraPos, 0, 0);
}




void Renderer::CreateVertexShader( ID3D11VertexShader** VertexShader, ID3D11InputLayout** VertexLayout, const char* FileName )
{

	FILE* file;
	long int fsize;

	file = fopen(FileName, "rb");
	assert(file);

	fsize = _filelength(_fileno(file));
	unsigned char* buffer = new unsigned char[fsize];
	fread(buffer, fsize, 1, file);
	fclose(file);

	m_Device->CreateVertexShader(buffer, fsize, NULL, VertexShader);


	D3D11_INPUT_ELEMENT_DESC layout[] =
	{
		{ "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
		{ "NORMAL",   0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 4 * 3, D3D11_INPUT_PER_VERTEX_DATA, 0 },
		{ "COLOR",    0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 4 * 6, D3D11_INPUT_PER_VERTEX_DATA, 0 },
		{ "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 4 * 10, D3D11_INPUT_PER_VERTEX_DATA, 0 }
	};
	UINT numElements = ARRAYSIZE(layout);

	m_Device->CreateInputLayout(layout,
		numElements,
		buffer,
		fsize,
		VertexLayout);

	delete[] buffer;
}



void Renderer::CreatePixelShader( ID3D11PixelShader** PixelShader, const char* FileName )
{
	FILE* file;
	long int fsize;

	file = fopen(FileName, "rb");
	assert(file);

	fsize = _filelength(_fileno(file));
	unsigned char* buffer = new unsigned char[fsize];
	fread(buffer, fsize, 1, file);
	fclose(file);

	m_Device->CreatePixelShader(buffer, fsize, NULL, PixelShader);

	delete[] buffer;
}


