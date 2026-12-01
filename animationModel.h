#pragma once

#include <unordered_map>

#include "assimp/cimport.h"
#include "assimp/scene.h"
#include "assimp/postprocess.h"
#include "assimp/matrix4x4.h"
#pragma comment (lib, "assimp-vc143-mt.lib")

#include "component.h"
#include "MeshSimplify.h"

struct BONE;

//変形後頂点構造体
struct DEFORM_VERTEX
{
	aiVector3D Position;
	aiVector3D Normal;
	int				BoneNum;
	std::string		BoneName[4];//本来はボーンインデックスで管理するべき
	float			BoneWeight[4];
	BONE*			Bone[4];// cached once after Load, so Update needs no string lookups
};

//ボーン構造体
struct BONE
{
	aiMatrix4x4 Matrix;
	aiMatrix4x4 AnimationMatrix;
	aiMatrix4x4 OffsetMatrix;
};

class AnimationModel : public Component
{
private:
	const aiScene* m_AiScene = nullptr;
	std::unordered_map<std::string, const aiScene*> m_Animation;

	ID3D11Buffer**	m_VertexBuffer;
	ID3D11Buffer**	m_IndexBuffer;

	std::unordered_map<std::string, ID3D11ShaderResourceView*> m_Texture;

	std::vector<DEFORM_VERTEX>* m_DeformVertex;//変形後頂点データ
	std::unordered_map<std::string, BONE> m_Bone;//ボーンデータ（名前で参照）

	// Auto-scale (see SetTargetHeight)
	float m_TargetHeight = 0.0f;   // 0 = off: draw the model at the size it was exported
	float m_FitScale = 1.0f;
	float m_FitOffsetY = 0.0f;
	bool  m_FitDone = false;

	// Level of detail (see SetDetail)
	struct MeshDetail
	{
		std::vector<uint32_t>     originalIndices;  // the full mesh
		MeshSimplify::Progressive progressive;      // built the first time detail < 1
		std::vector<char>         used;             // vertices the current triangles use
		unsigned int              indexCount = 0;   // indices in the current index buffer
	};
	std::vector<MeshDetail> m_MeshDetail;
	float m_DetailLevel = 1.0f;
	void SetIndices(unsigned int m, const std::vector<uint32_t>& indices);

	void CreateBone(aiNode* Node);
	void UpdateBoneMatrix(aiNode* Node, aiMatrix4x4 Matrix);

public:
	using Component::Component;

	void Load( const char *FileName );
	void LoadAnimation( const char *FileName, const char *Name );
	void Uninit() override;
	void Update(const char* AnimationName1, float Frame1,
				const char* AnimationName2, float Frame2, float Blend);
	void Draw() override;

	// Make the model Height units tall (feet at y = 0), measured on its first pose.
	// Leaves the owner's m_Scale at 1, so swapping models needs no scale tuning.
	void SetTargetHeight(float Height) { m_TargetHeight = Height; m_FitDone = false; }

	// Level of detail: draw Detail (0..1) of the model's triangles. Below 1 the model is
	// simplified (MeshSimplify) the first time, which takes a moment; after that any level
	// is quick. Vertices no triangle uses are not skinned, so it saves CPU time too.
	void SetDetail(float Detail);
	float GetDetail() const { return m_DetailLevel; }
	unsigned int GetTriangleCount() const;       // drawn now
	unsigned int GetFullTriangleCount() const;   // at detail 1
	unsigned int GetMinTriangleCount() const;    // lowest it can go (known after the first simplify)
};