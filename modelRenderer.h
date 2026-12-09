#pragma once



// マテリアル構造体
struct MODEL_MATERIAL
{
	char						Name[256];
	MATERIAL					Material;
	char						TextureName[256];
	ID3D11ShaderResourceView*	Texture;

};


// 描画サブセット構造体
struct SUBSET
{
	unsigned int	StartIndex;
	unsigned int	IndexNum;
	MODEL_MATERIAL	Material;
};


// モデル構造体
struct MODEL_OBJ
{
	VERTEX_3D		*VertexArray;
	unsigned int	VertexNum;

	unsigned int	*IndexArray;
	unsigned int	IndexNum;

	SUBSET			*SubsetArray;
	unsigned int	SubsetNum;
};

struct MODEL
{
	ID3D11Buffer*	VertexBuffer;
	ID3D11Buffer*	IndexBuffer;

	SUBSET*			SubsetArray;
	unsigned int	SubsetNum;
};


#include "component.h"
#include <string>
#include <unordered_map>
#include <vector>


class ModelRenderer : public Component
{
private:

	static std::unordered_map<std::string, MODEL*> m_ModelPool;

	static void LoadModel(const char *FileName, MODEL *Model, bool FlipU = true);
	static void LoadObj( const char *FileName, MODEL_OBJ *ModelObj, bool FlipU = true );
	static void LoadMaterial( const char *FileName, MODEL_MATERIAL **MaterialArray, unsigned int *MaterialNum );

	MODEL* m_Model{};

	bool m_Flash = false;

public:

	static void Preload( const char *FileName, bool FlipU = true );	// any thread (the loading worker)
	static void UnloadAll();
	// Load these files on a background thread (the title screen calls it), so Load finds them
	// in the pool later. Load waits if the thread is still on the file it asks for.
	static void PreloadAsync(std::vector<std::string> files, bool FlipU);
	static void WaitPreload();	// blocks until the preload thread has finished (any thread may call it)
	static void StopPreload();	// waits for the thread (skips the files not started); at exit


	using Component::Component;

	// FlipU = true (default) mirrors U the way this loader always has (older models rely on it).
	// Pass false for OBJ files with ordinary UVs (Blender / Tripo exports with a texture atlas,
	// such as the held weapons): flipping U there scrambles the texture.
	void Load( const char *FileName, bool FlipU = true );
	void Draw() override;
	// Many copies in one draw call per subset: the caller binds instancedVS and its input layout
	// and fills instances (vertex buffer slot 1, stride bytes per copy) with count copies.
	void DrawInstanced(ID3D11Buffer* instances, UINT stride, UINT count, UINT first = 0);   // first: instance to start at

	void SetFlash(bool Flash) { m_Flash = Flash; }

};