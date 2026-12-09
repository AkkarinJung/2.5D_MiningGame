
#define _CRT_SECURE_NO_WARNINGS
#include <stdio.h>
#include <shlwapi.h>
#pragma comment(lib, "shlwapi.lib")

#include "main.h"
#include "renderer.h"
#include "modelRenderer.h"
#include <mutex>
#include <thread>
#include <atomic>
#include <objbase.h>
#include <sys/stat.h>
#include <cstdint>



std::unordered_map<std::string, MODEL*> ModelRenderer::m_ModelPool;

// Textures shared between models: many models use the same file (all trees use one bark
// texture), so it is loaded once. Every subset that uses it holds one reference (AddRef), and
// UnloadAll releases each subset's reference as before, so the counts stay balanced.
static std::unordered_map<std::string, ID3D11ShaderResourceView*> g_TextureCache;

// Background preload: one lock for the pool and the texture cache, held while a model loads, so
// the game thread and the preload thread never load the same file twice or touch the maps at once.
// (Creating buffers and textures on another thread is fine: the D3D11 device is thread-safe.)
static std::recursive_mutex g_PoolMutex;
static std::thread g_PreloadThread;
static std::atomic<bool> g_PreloadStop(false);
static std::atomic<bool> g_PreloadRunning(false);	// set before the thread starts, cleared when it ends

// ---- Binary cache (folder "cache", made on first use, safe to delete at any time)
// An OBJ is text: loading it means reading every number twice with fscanf, which is slow for
// big models (a tree is ~1 MB of text). After the first load the finished arrays (vertices,
// indices, subsets with their materials) are written as raw bytes to cache\mesh, and the next
// run reads them back in one go. Textures are kept as DDS with their mipmaps already made
// (cache\tex), so no PNG decode or mipmap generation either.
// Freshness: the mesh file stores the OBJ's and MTL's size and time and is rebuilt when either
// differs; a texture's cache file name contains the PNG's size and time.
namespace
{
	const uint32_t kMeshMagic = 0x4853454Du;	// "MESH"
	const uint32_t kMeshVersion = 1;

	struct MeshHeader
	{
		uint32_t magic, version, flipU, vertexSize, subsetSize;
		int64_t objSize, objTime, mtlSize, mtlTime;
		uint32_t vertexNum, indexNum, subsetNum;
	};

	void FileStamp(const std::string& path, int64_t& size, int64_t& time)
	{
		struct _stat64 st;
		if (_stat64(path.c_str(), &st) == 0)
		{
			size = st.st_size;
			time = st.st_mtime;
		}
		else
			size = time = -1;
	}

	// "asset\model\X.obj" -> "cache\mesh\asset_model_X_obj"
	std::string CachePath(const char* folder, const std::string& source, const char* suffix)
	{
		std::string name = source;
		for (char& c : name)
			if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')))
				c = '_';
		CreateDirectoryA("cache", nullptr);		// fails harmlessly when it already exists
		CreateDirectoryA((std::string("cache\\") + folder).c_str(), nullptr);
		return std::string("cache\\") + folder + "\\" + name + suffix;
	}

	// the .mtl next to the .obj (the Nature pack and the weapons name it after the model)
	std::string MtlPath(const char* objFile)
	{
		std::string mtl = objFile;
		const size_t dot = mtl.find_last_of('.');
		return (dot == std::string::npos ? mtl : mtl.substr(0, dot)) + ".mtl";
	}

	void FillHeader(MeshHeader& h, const char* fileName, bool flipU)
	{
		memset(&h, 0, sizeof(h));
		h.magic = kMeshMagic;
		h.version = kMeshVersion;
		h.flipU = flipU ? 1u : 0u;
		h.vertexSize = sizeof(VERTEX_3D);
		h.subsetSize = sizeof(SUBSET);
		FileStamp(fileName, h.objSize, h.objTime);
		FileStamp(MtlPath(fileName), h.mtlSize, h.mtlTime);
	}

	bool ReadMeshCache(const char* fileName, bool flipU, MODEL_OBJ* obj)
	{
		MeshHeader want, got;
		FillHeader(want, fileName, flipU);
		if (want.objSize < 0)
			return false;
		FILE* f = fopen(CachePath("mesh", std::string(fileName) + (flipU ? "" : "_nf"), ".bin").c_str(), "rb");
		if (!f)
			return false;
		bool ok = fread(&got, sizeof(got), 1, f) == 1 &&
			got.magic == want.magic && got.version == want.version && got.flipU == want.flipU &&
			got.vertexSize == want.vertexSize && got.subsetSize == want.subsetSize &&
			got.objSize == want.objSize && got.objTime == want.objTime &&
			got.mtlSize == want.mtlSize && got.mtlTime == want.mtlTime &&
			got.vertexNum > 0 && got.indexNum > 0;
		if (ok)
		{
			obj->VertexNum = got.vertexNum;
			obj->IndexNum = got.indexNum;
			obj->SubsetNum = got.subsetNum;
			obj->VertexArray = new VERTEX_3D[got.vertexNum];
			obj->IndexArray = new unsigned int[got.indexNum];
			obj->SubsetArray = new SUBSET[got.subsetNum > 0 ? got.subsetNum : 1];
			ok = fread(obj->VertexArray, sizeof(VERTEX_3D), got.vertexNum, f) == got.vertexNum &&
				fread(obj->IndexArray, sizeof(unsigned int), got.indexNum, f) == got.indexNum &&
				fread(obj->SubsetArray, sizeof(SUBSET), got.subsetNum, f) == got.subsetNum;
			if (!ok)
			{
				delete[] obj->VertexArray;
				delete[] obj->IndexArray;
				delete[] obj->SubsetArray;
			}
			else
				for (unsigned int i = 0; i < got.subsetNum; i++)
					obj->SubsetArray[i].Material.Texture = nullptr;	// a pointer from the old run
		}
		fclose(f);
		return ok;
	}

	void WriteMeshCache(const char* fileName, bool flipU, const MODEL_OBJ* obj)
	{
		MeshHeader h;
		FillHeader(h, fileName, flipU);
		if (h.objSize < 0)
			return;
		h.vertexNum = obj->VertexNum;
		h.indexNum = obj->IndexNum;
		h.subsetNum = obj->SubsetNum;
		const std::string path = CachePath("mesh", std::string(fileName) + (flipU ? "" : "_nf"), ".bin");
		const std::string temp = path + ".tmp";	// written whole, then renamed: never half a file
		FILE* f = fopen(temp.c_str(), "wb");
		if (!f)
			return;
		const bool ok = fwrite(&h, sizeof(h), 1, f) == 1 &&
			fwrite(obj->VertexArray, sizeof(VERTEX_3D), obj->VertexNum, f) == obj->VertexNum &&
			fwrite(obj->IndexArray, sizeof(unsigned int), obj->IndexNum, f) == obj->IndexNum &&
			fwrite(obj->SubsetArray, sizeof(SUBSET), obj->SubsetNum, f) == obj->SubsetNum;
		fclose(f);
		if (ok)
			MoveFileExA(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING);
		else
			DeleteFileA(temp.c_str());
	}

	// A texture with mipmaps: from cache\tex if there, else from the PNG (then cached)
	HRESULT LoadTextureCached(const std::string& file, ID3D11ShaderResourceView** srv)
	{
		int64_t size, time;
		FileStamp(file, size, time);
		if (size < 0)
			return E_FAIL;
		char stamp[64];
		snprintf(stamp, sizeof(stamp), "_%lld_%lld.dds", (long long)size, (long long)time);
		const std::string cachePath = CachePath("tex", file, stamp);
		wchar_t wcache[MAX_PATH], wfile[MAX_PATH];
		MultiByteToWideChar(CP_ACP, 0, cachePath.c_str(), -1, wcache, MAX_PATH);
		MultiByteToWideChar(CP_ACP, 0, file.c_str(), -1, wfile, MAX_PATH);

		TexMetadata metadata;
		ScratchImage image;
		if (SUCCEEDED(LoadFromDDSFile(wcache, DDS_FLAGS_NONE, &metadata, image)))
			return CreateShaderResourceView(Renderer::GetDevice(), image.GetImages(), image.GetImageCount(), metadata, srv);

		HRESULT hr = LoadFromWICFile(wfile, WIC_FLAGS_NONE, &metadata, image);
		if (FAILED(hr))
			return hr;
		// Mipmaps: smaller copies of the texture for distant pixels, so detailed textures
		// (leaves, grass) do not shimmer when the model is small on screen
		ScratchImage mips;
		if (metadata.mipLevels <= 1 &&
			SUCCEEDED(GenerateMipMaps(image.GetImages(), image.GetImageCount(), metadata, TEX_FILTER_DEFAULT, 0, mips)))
		{
			const std::wstring temp = std::wstring(wcache) + L".tmp";
			if (SUCCEEDED(SaveToDDSFile(mips.GetImages(), mips.GetImageCount(), mips.GetMetadata(), DDS_FLAGS_NONE, temp.c_str())))
				MoveFileExW(temp.c_str(), wcache, MOVEFILE_REPLACE_EXISTING);
			return CreateShaderResourceView(Renderer::GetDevice(), mips.GetImages(), mips.GetImageCount(), mips.GetMetadata(), srv);
		}
		return CreateShaderResourceView(Renderer::GetDevice(), image.GetImages(), image.GetImageCount(), metadata, srv);
	}
}


void ModelRenderer::Draw()
{

	// 頂点バッファ設定
	UINT stride = sizeof(VERTEX_3D);
	UINT offset = 0;
	Renderer::GetDeviceContext()->IASetVertexBuffers(0, 1, &m_Model->VertexBuffer, &stride, &offset);

	// インデックスバッファ設定
	Renderer::GetDeviceContext()->IASetIndexBuffer(m_Model->IndexBuffer, DXGI_FORMAT_R32_UINT, 0);

	// プリミティブトポロジ設定
	Renderer::GetDeviceContext()->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);


	for( unsigned int i = 0; i < m_Model->SubsetNum; i++ )
	{

		if (m_Flash)
		{
			MATERIAL material{};
			material.Diffuse = { 1.0f, 1.0f, 1.0f, 1.0f };
			material.TextureEnable = false;
			Renderer::SetMaterial(material);
		}
		else
		{
			// マテリアル設定
			Renderer::SetMaterial(m_Model->SubsetArray[i].Material.Material);

			// テクスチャ設定
			if (m_Model->SubsetArray[i].Material.Texture)
				Renderer::GetDeviceContext()->PSSetShaderResources(0, 1, &m_Model->SubsetArray[i].Material.Texture);
		}

		// ポリゴン描画
		Renderer::GetDeviceContext()->DrawIndexed(m_Model->SubsetArray[i].IndexNum, m_Model->SubsetArray[i].StartIndex, 0);
	}

}

void ModelRenderer::DrawInstanced(ID3D11Buffer* instances, UINT stride, UINT count, UINT first)
{
	if (!m_Model || !instances || count == 0)
		return;
	ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
	ID3D11Buffer* buffers[2] = { m_Model->VertexBuffer, instances };
	UINT strides[2] = { sizeof(VERTEX_3D), stride };
	UINT offsets[2] = { 0, first * stride };      // the instance buffer read from entry 'first'
	ctx->IASetVertexBuffers(0, 2, buffers, strides, offsets);
	ctx->IASetIndexBuffer(m_Model->IndexBuffer, DXGI_FORMAT_R32_UINT, 0);
	ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
	for (unsigned int i = 0; i < m_Model->SubsetNum; i++)
	{
		Renderer::SetMaterial(m_Model->SubsetArray[i].Material.Material);
		if (m_Model->SubsetArray[i].Material.Texture)
			ctx->PSSetShaderResources(0, 1, &m_Model->SubsetArray[i].Material.Texture);
		ctx->DrawIndexedInstanced(m_Model->SubsetArray[i].IndexNum, count, m_Model->SubsetArray[i].StartIndex, 0, 0);
	}
}

void ModelRenderer::Preload(const char *FileName, bool FlipU)
{
	const std::string key = FlipU ? std::string(FileName) : std::string(FileName) + "|noflip";	// as Load
	std::lock_guard<std::recursive_mutex> lock(g_PoolMutex);
	if (m_ModelPool.count(key) > 0)
	{
		return;
	}

	MODEL* model = new MODEL;
	LoadModel(FileName, model, FlipU);

	m_ModelPool[key] = model;

}


void ModelRenderer::PreloadAsync(std::vector<std::string> files, bool FlipU)
{
	if (g_PreloadThread.joinable())
		return;						// already started (the title screen can come back)
	g_PreloadStop = false;
	g_PreloadRunning = true;
	g_PreloadThread = std::thread([files, FlipU]()
	{
		CoInitializeEx(nullptr, COINIT_MULTITHREADED);	// WIC texture loading needs COM on this thread
		for (const std::string& file : files)
		{
			if (g_PreloadStop)
				break;
			const std::string key = FlipU ? file : file + "|noflip";
			std::lock_guard<std::recursive_mutex> lock(g_PoolMutex);
			if (m_ModelPool.count(key) > 0)
				continue;
			MODEL* model = new MODEL;
			LoadModel(file.c_str(), model, FlipU);
			m_ModelPool[key] = model;
		}
		CoUninitialize();
		g_PreloadRunning = false;
	});
}

void ModelRenderer::WaitPreload()
{
	// a flag rather than join(): Manager::Uninit may join the thread at the same time
	while (g_PreloadRunning)
		Sleep(5);
}

void ModelRenderer::StopPreload()
{
	g_PreloadStop = true;
	if (g_PreloadThread.joinable())
		g_PreloadThread.join();
}


void ModelRenderer::UnloadAll()
{
	StopPreload();
	std::lock_guard<std::recursive_mutex> lock(g_PoolMutex);
	for (std::pair<const std::string, MODEL*> pair : m_ModelPool)
	{
		if (pair.second->VertexBuffer) pair.second->VertexBuffer->Release();
		if (pair.second->IndexBuffer) pair.second->IndexBuffer->Release();

		for (unsigned int i = 0; i < pair.second->SubsetNum; i++)
		{
			if (pair.second->SubsetArray[i].Material.Texture)
				pair.second->SubsetArray[i].Material.Texture->Release();
		}

		delete[] pair.second->SubsetArray;

		delete pair.second;
	}

	m_ModelPool.clear();
	g_TextureCache.clear();		// its textures were released with the subsets above
}


void ModelRenderer::Load(const char *FileName, bool FlipU)
{
	// the same file loaded both ways is two different models in the pool
	const std::string key = FlipU ? std::string(FileName) : std::string(FileName) + "|noflip";
	std::lock_guard<std::recursive_mutex> lock(g_PoolMutex);
	if (m_ModelPool.count(key) > 0)
	{
		m_Model = m_ModelPool[key];
		return;
	}

	m_Model = new MODEL;
	LoadModel(FileName, m_Model, FlipU);

	m_ModelPool[key] = m_Model;

}

void ModelRenderer::LoadModel( const char *FileName, MODEL *Model, bool FlipU)
{

	MODEL_OBJ modelObj;
	if (!ReadMeshCache(FileName, FlipU, &modelObj))	// binary cache first (see above)
	{
		LoadObj( FileName, &modelObj, FlipU );
		WriteMeshCache(FileName, FlipU, &modelObj);
	}



	// 頂点バッファ生成
	{
		D3D11_BUFFER_DESC bd;
		ZeroMemory( &bd, sizeof(bd) );
		bd.Usage = D3D11_USAGE_DEFAULT;
		bd.ByteWidth = sizeof( VERTEX_3D ) * modelObj.VertexNum;
		bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
		bd.CPUAccessFlags = 0;

		D3D11_SUBRESOURCE_DATA sd;
		ZeroMemory( &sd, sizeof(sd) );
		sd.pSysMem = modelObj.VertexArray;

		Renderer::GetDevice()->CreateBuffer( &bd, &sd, &Model->VertexBuffer );
	}


	// インデックスバッファ生成
	{
		D3D11_BUFFER_DESC bd;
		ZeroMemory( &bd, sizeof(bd) );
		bd.Usage = D3D11_USAGE_DEFAULT;
		bd.ByteWidth = sizeof( unsigned int ) * modelObj.IndexNum;
		bd.BindFlags = D3D11_BIND_INDEX_BUFFER;
		bd.CPUAccessFlags = 0;

		D3D11_SUBRESOURCE_DATA sd;
		ZeroMemory( &sd, sizeof(sd) );
		sd.pSysMem = modelObj.IndexArray;

		Renderer::GetDevice()->CreateBuffer( &bd, &sd, &Model->IndexBuffer );
	}

	// サブセット設定
	{
		Model->SubsetArray = new SUBSET[ modelObj.SubsetNum ];
		Model->SubsetNum = modelObj.SubsetNum;

		for( unsigned int i = 0; i < modelObj.SubsetNum; i++ )
		{
			Model->SubsetArray[i].StartIndex = modelObj.SubsetArray[i].StartIndex;
			Model->SubsetArray[i].IndexNum = modelObj.SubsetArray[i].IndexNum;

			Model->SubsetArray[i].Material.Material = modelObj.SubsetArray[i].Material.Material;

			Model->SubsetArray[i].Material.Texture = nullptr;

			// テクスチャ読み込み
			const std::string textureName = modelObj.SubsetArray[i].Material.TextureName;
			auto cached = g_TextureCache.find(textureName);
			if (!textureName.empty() && cached != g_TextureCache.end())
			{
				Model->SubsetArray[i].Material.Texture = cached->second;
				cached->second->AddRef();
				Model->SubsetArray[i].Material.Material.TextureEnable = true;
				continue;
			}
			if (!textureName.empty())
				LoadTextureCached(textureName, &Model->SubsetArray[i].Material.Texture);	// mipmapped, via cache\tex

			if (Model->SubsetArray[i].Material.Texture && !textureName.empty())
				g_TextureCache[textureName] = Model->SubsetArray[i].Material.Texture;

			if (Model->SubsetArray[i].Material.Texture)
				Model->SubsetArray[i].Material.Material.TextureEnable = true;
			else
				Model->SubsetArray[i].Material.Material.TextureEnable = false;

		}
	}

	delete[] modelObj.VertexArray;
	delete[] modelObj.IndexArray;
	delete[] modelObj.SubsetArray;

}






//モデル読込////////////////////////////////////////////
void ModelRenderer::LoadObj( const char *FileName, MODEL_OBJ *ModelObj, bool FlipU )
{

	char dir[MAX_PATH];
	strcpy (dir, FileName );
	PathRemoveFileSpec(dir);





	XMFLOAT3	*positionArray;
	XMFLOAT3	*normalArray;
	XMFLOAT2	*texcoordArray;

	unsigned int	positionNum = 0;
	unsigned int	normalNum = 0;
	unsigned int	texcoordNum = 0;
	unsigned int	vertexNum = 0;
	unsigned int	indexNum = 0;
	unsigned int	in = 0;
	unsigned int	subsetNum = 0;

	MODEL_MATERIAL	*materialArray = nullptr;
	unsigned int	materialNum = 0;

	char str[256];
	char *s;
	char c;


	FILE *file;
	file = fopen( FileName, "rt" );
	assert(file);



	//要素数カウント
	while( true )
	{
		fscanf( file, "%s", str );

		if( feof( file ) != 0 )
			break;

		if( strcmp( str, "v" ) == 0 )
		{
			positionNum++;
		}
		else if( strcmp( str, "vn" ) == 0 )
		{
			normalNum++;
		}
		else if( strcmp( str, "vt" ) == 0 )
		{
			texcoordNum++;
		}
		else if( strcmp( str, "usemtl" ) == 0 )
		{
			subsetNum++;
		}
		else if( strcmp( str, "f" ) == 0 )
		{
			in = 0;

			do
			{
				fscanf( file, "%s", str );
				vertexNum++;
				in++;
				c = fgetc( file );
			}
			while( c != '\n' && c!= '\r' );

			// Any polygon becomes a fan of in - 2 triangles (Blender exports can have 5+ sides)
			if( in >= 3 )
				indexNum += ( in - 2 ) * 3;
		}
	}


	//メモリ確保
	positionArray = new XMFLOAT3[ positionNum ];
	normalArray = new XMFLOAT3[ normalNum ];
	texcoordArray = new XMFLOAT2[ texcoordNum ];


	ModelObj->VertexArray = new VERTEX_3D[ vertexNum ];
	ModelObj->VertexNum = vertexNum;

	ModelObj->IndexArray = new unsigned int[ indexNum ];
	ModelObj->IndexNum = indexNum;

	ModelObj->SubsetArray = new SUBSET[ subsetNum ];
	ModelObj->SubsetNum = subsetNum;




	//要素読込
	XMFLOAT3 *position = positionArray;
	XMFLOAT3 *normal = normalArray;
	XMFLOAT2 *texcoord = texcoordArray;

	unsigned int vc = 0;
	unsigned int ic = 0;
	unsigned int sc = 0;


	fseek( file, 0, SEEK_SET );

	while( true )
	{
		fscanf( file, "%s", str );

		if( feof( file ) != 0 )
			break;

		if( strcmp( str, "mtllib" ) == 0 )
		{
			//マテリアルファイル
			fscanf( file, "%s", str );

			char path[256];
			strcpy( path, dir );
			strcat( path, "\\" );
			strcat( path, str );

			LoadMaterial( path, &materialArray, &materialNum );
		}
		else if( strcmp( str, "o" ) == 0 )
		{
			//オブジェクト名
			fscanf( file, "%s", str );
		}
		else if( strcmp( str, "v" ) == 0 )
		{
			//頂点座標
			fscanf( file, "%f", &position->x );
			fscanf( file, "%f", &position->y );
			fscanf( file, "%f", &position->z );
			position++;
		}
		else if( strcmp( str, "vn" ) == 0 )
		{
			//法線
			fscanf( file, "%f", &normal->x );
			fscanf( file, "%f", &normal->y );
			fscanf( file, "%f", &normal->z );
			normal++;
		}
		else if( strcmp( str, "vt" ) == 0 )
		{
			//テクスチャ座標
			fscanf( file, "%f", &texcoord->x );
			fscanf( file, "%f", &texcoord->y );
			if (FlipU)
				texcoord->x = 1.0f - texcoord->x;
			texcoord->y = 1.0f - texcoord->y;
			texcoord++;
		}
		else if( strcmp( str, "usemtl" ) == 0 )
		{
			//マテリアル
			fscanf( file, "%s", str );

			if( sc != 0 )
				ModelObj->SubsetArray[ sc - 1 ].IndexNum = ic - ModelObj->SubsetArray[ sc - 1 ].StartIndex;

			ModelObj->SubsetArray[ sc ].StartIndex = ic;


			for( unsigned int i = 0; i < materialNum; i++ )
			{
				if( strcmp( str, materialArray[i].Name ) == 0 )
				{
					ModelObj->SubsetArray[ sc ].Material.Material = materialArray[i].Material;
					strcpy( ModelObj->SubsetArray[ sc ].Material.TextureName, materialArray[i].TextureName );
					strcpy( ModelObj->SubsetArray[ sc ].Material.Name, materialArray[i].Name );

					break;
				}
			}

			sc++;
			
		}
		else if( strcmp( str, "f" ) == 0 )
		{
			//面
			in = 0;
			const unsigned int first = vc;	// this polygon's first vertex

			do
			{
				fscanf( file, "%s", str );

				s = strtok( str, "/" );	
				ModelObj->VertexArray[vc].Position = positionArray[ atoi( s ) - 1 ];
				if( s[ strlen( s ) + 1 ] != '/' )
				{
					//テクスチャ座標が存在しない場合もある
					s = strtok( nullptr, "/" );
					ModelObj->VertexArray[vc].TexCoord = texcoordArray[ atoi( s ) - 1 ];
				}
				s = strtok( nullptr, "/" );	
				ModelObj->VertexArray[vc].Normal = normalArray[ atoi( s ) - 1 ];

				ModelObj->VertexArray[vc].Diffuse = XMFLOAT4( 1.0f, 1.0f, 1.0f, 1.0f );

				vc++;

				in++;
				c = fgetc( file );
			}
			while( c != '\n' && c != '\r' );

			// Fan triangulation: (0,1,2), (0,2,3), (0,3,4)... Quads come out as before.
			for( unsigned int k = 1; k + 1 < in; k++ )
			{
				ModelObj->IndexArray[ic++] = first;
				ModelObj->IndexArray[ic++] = first + k;
				ModelObj->IndexArray[ic++] = first + k + 1;
			}
		}
	}


	if( sc != 0 )
		ModelObj->SubsetArray[ sc - 1 ].IndexNum = ic - ModelObj->SubsetArray[ sc - 1 ].StartIndex;


	fclose( file );


	delete[] positionArray;
	delete[] normalArray;
	delete[] texcoordArray;
	delete[] materialArray;
}




//マテリアル読み込み///////////////////////////////////////////////////////////////////
void ModelRenderer::LoadMaterial( const char *FileName, MODEL_MATERIAL **MaterialArray, unsigned int *MaterialNum )
{

	char dir[MAX_PATH];
	strcpy(dir, FileName);
	PathRemoveFileSpec(dir);



	char str[256];

	FILE *file;
	file = fopen( FileName, "rt" );
	assert(file);

	MODEL_MATERIAL *materialArray;
	unsigned int materialNum = 0;

	//要素数カウント
	while( true )
	{
		fscanf( file, "%s", str );

		if( feof( file ) != 0 )
			break;


		if( strcmp( str, "newmtl" ) == 0 )
		{
			materialNum++;
		}
	}


	//メモリ確保
	materialArray = new MODEL_MATERIAL[ materialNum ];


	//要素読込
	int mc = -1;

	fseek( file, 0, SEEK_SET );

	while( true )
	{
		fscanf( file, "%s", str );

		if( feof( file ) != 0 )
			break;


		if( strcmp( str, "newmtl" ) == 0 )
		{
			//マテリアル名
			mc++;
			fscanf( file, "%s", materialArray[ mc ].Name );
			strcpy( materialArray[ mc ].TextureName, "" );

			materialArray[mc].Material.Ambient =
				XMFLOAT4(1.0f, 1.0f, 1.0f, 1.0f);

			materialArray[mc].Material.Diffuse =
				XMFLOAT4(1.0f, 1.0f, 1.0f, 1.0f);

			materialArray[mc].Material.Specular =
				XMFLOAT4(0.5f, 0.5f, 0.5f, 1.0f);

			materialArray[mc].Material.Emission =
				XMFLOAT4(0.0f, 0.0f, 0.0f, 0.0f);

			materialArray[mc].Material.Shininess = 1.0f;

			materialArray[mc].Material.TextureEnable = false;
		}
		else if( strcmp( str, "Ka" ) == 0 )
		{
			//アンビエント
			fscanf( file, "%f", &materialArray[ mc ].Material.Ambient.x );
			fscanf( file, "%f", &materialArray[ mc ].Material.Ambient.y );
			fscanf( file, "%f", &materialArray[ mc ].Material.Ambient.z );
			materialArray[ mc ].Material.Ambient.w = 1.0f;
		}
		else if( strcmp( str, "Kd" ) == 0 )
		{
			//ディフューズ
			fscanf( file, "%f", &materialArray[ mc ].Material.Diffuse.x );
			fscanf( file, "%f", &materialArray[ mc ].Material.Diffuse.y );
			fscanf( file, "%f", &materialArray[ mc ].Material.Diffuse.z );
			materialArray[ mc ].Material.Diffuse.w = 1.0f;
		}
		else if( strcmp( str, "Ks" ) == 0 )
		{
			//スペキュラ
			fscanf( file, "%f", &materialArray[ mc ].Material.Specular.x );
			fscanf( file, "%f", &materialArray[ mc ].Material.Specular.y );
			fscanf( file, "%f", &materialArray[ mc ].Material.Specular.z );
			materialArray[ mc ].Material.Specular.w = 1.0f;
		}
		else if( strcmp( str, "Ns" ) == 0 )
		{
			//スペキュラ強度
			fscanf( file, "%f", &materialArray[ mc ].Material.Shininess );
		}
		else if( strcmp( str, "d" ) == 0 )
		{
			//アルファ
			fscanf( file, "%f", &materialArray[ mc ].Material.Diffuse.w );
		}
		else if( strcmp( str, "map_Kd" ) == 0 )
		{
			//テクスチャ
			fscanf( file, "%s", str );

			char path[256];
			strcpy( path, dir );
			strcat( path, "\\" );
			strcat( path, str );

			strcat( materialArray[ mc ].TextureName, path );
		}
	}

	fclose(file);

	*MaterialArray = materialArray;
	*MaterialNum = materialNum;
}

