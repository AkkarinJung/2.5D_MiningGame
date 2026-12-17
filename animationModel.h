#pragma once

#include <unordered_map>
#include <unordered_set>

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
	int				BoneIndex[4];// GPU skinning: index into the bone palette (m_SkinBones)
};

// GPU skinning (M9/M10): the vertex format of the static skinned vertex buffers.
// Matches VS_SKIN_IN in shader\skinnedLitVS.hlsl.
struct VERTEX_SKIN
{
	XMFLOAT3 Position;
	XMFLOAT3 Normal;
	XMFLOAT4 Diffuse;
	XMFLOAT2 TexCoord;
	UINT     BoneIndex[4];
	float    BoneWeight[4];
};

//ボーン構造体
struct BONE
{
	aiMatrix4x4 Matrix;
	aiMatrix4x4 AnimationMatrix;
	aiMatrix4x4 OffsetMatrix;
	aiMatrix4x4 World;			// P4: the bone's pose in model space (before the fit scale), for sockets
};

// Hair that moves (secondary motion). Tripo / Mixamo models have no hair bones: the hair is part
// of the one body mesh and weighted 100% to the head, so it moves like a helmet. SetHair (before
// Load) finds the hair that hangs below the head, gives it two extra "hair bones" (root to middle,
// middle to tip), and a small spring simulation swings them each Update: the hair lags behind
// when the character runs or turns, settles with a bounce, hangs under gravity and stays out of
// the body.
struct HairSetup
{
	const char* headBone = "mixamorig:Head";   // the hair is weighted to this bone (and its children)
	const char* bodyBone = "mixamorig:Spine2"; // the hair is kept outside a sphere around this bone
	float rootHeight = 0.62f;   // hair starts moving below this height (0 = feet, 1 = top of the model)
	float minDrop = 0.08f;      // a part counts as hair if it hangs at least this far below the root
};

// The spring settings, shared by every model with hair (F1 > Character > Hair)
struct HairPhysics
{
	bool  enabled = true;
	float amount = 1.0f;        // 0 = stiff (as before), 1 = full swing
	float stiffness = 80.0f;    // pull back to the modelled shape (higher = faster, tighter swing)
	float damping = 6.0f;       // how quickly a swing dies out (higher = less bounce)
	float drag = 0.8f;          // air drag: how far the hair trails behind while moving
	float gravity = 3.0f;       // pull down (world units / s^2), so the hair hangs when the head tilts
	float maxAngle = 55.0f;     // degrees each segment may swing away from its modelled direction
	float wind = 0.5f;          // a gentle idle sway (0 = none)
	bool  collide = true;       // keep the hair outside the body
};

class AnimationModel : public Component
{
private:
	// ---- Hair (see HairSetup above)
	bool        m_HairWanted = false;
	HairSetup   m_HairSetup;
	bool        m_HairReady = false;          // hair found and weighted to the hair bones
	int         m_HairVertices = 0;
	BONE*       m_HairHead = nullptr;
	BONE*       m_HairBody = nullptr;
	BONE*       m_HairBone[2] = { nullptr, nullptr };
	aiVector3D  m_HairJoint[3];               // root, middle, tip in the bind pose (mesh space)
	float       m_HairBodyRatio = 0.0f;       // body sphere radius / first segment length
	XMFLOAT4X4  m_HairWorld;                  // the owner's world matrix this frame (SetHairWorld)
	bool        m_HairHasWorld = false;
	XMFLOAT3    m_HairPos[3]{}, m_HairVel[3]{}, m_HairPrevTarget[3]{};
	bool        m_HairSimValid = false;
	double      m_HairLastTime = 0.0;
	float       m_HairClock = 0.0f;           // seconds, for the wind
	void SetupHair();                         // in Load, before the GPU buffers are made
	void UpdateHair();                        // in Update, after the bones are posed
	void HairAtRest();

	const aiScene* m_AiScene = nullptr;
	std::unordered_map<std::string, const aiScene*> m_Animation;
	std::unordered_set<std::string> m_NoLoop;   // clips that play once and hold their last pose

	ID3D11Buffer**	m_VertexBuffer;
	ID3D11Buffer**	m_IndexBuffer;

	std::unordered_map<std::string, ID3D11ShaderResourceView*> m_Texture;

	std::vector<DEFORM_VERTEX>* m_DeformVertex;//変形後頂点データ
	std::unordered_map<std::string, BONE> m_Bone;//ボーンデータ（名前で参照）

	// Auto-scale (see SetTargetHeight)
	float m_TargetHeight = 0.0f;   // 0 = off: draw the model at the size it was exported
	float m_RootPitch = 0.0f;      // see SetRootPitch
	std::unordered_map<std::string, float> m_HipsTurn;  // see SetClipHipsTurn
	float m_HairSwing = 1.0f;      // see SetHairSwing
	float m_FitScale = 1.0f;
	float m_FitOffsetY = 0.0f;
	bool  m_FitDone = false;

	// GPU skinning (M9/M10): static vertex buffers with bone indices and weights, one matrix
	// per bone uploaded each Update (b8), and skinnedLitVS doing the blending on the GPU.
	// The CPU path above stays as a fallback (F1 toggle, or a model with too many bones).
	static const int kMaxSkinBones = 128;     // MAX_BONES in skinnedLitVS.hlsl
	ID3D11Buffer**      m_SkinVertexBuffer = nullptr;
	ID3D11Buffer*       m_BoneBuffer = nullptr;
	ID3D11VertexShader* m_SkinVS = nullptr;
	ID3D11VertexShader* m_SkinVSOverride = nullptr;   // P5: e.g. the outline shader for one Draw
	ID3D11InputLayout*  m_SkinLayout = nullptr;
	std::vector<BONE*>  m_SkinBones;          // the bone palette, in BoneIndex order
	bool                m_GpuReady = false;   // all of the above were created
	void CreateGpuSkinning();
	// All meshes in one vertex + index buffer (GPU path, full detail): a model in many parts (the
	// Warrior: 50) binds them once, and passes that need no texture (outline, shadows, the
	// behind-walls stencil) draw it in a single call
	ID3D11Buffer*         m_MergedVB = nullptr;
	ID3D11Buffer*         m_MergedIB = nullptr;
	unsigned int          m_MergedIndexCount = 0;
	std::vector<UINT>     m_MeshFirstIndex, m_MeshIndexCount;
	std::vector<INT>      m_MeshBaseVertex;
	// Texture atlas (GPU merged path): the parts' textures packed into one texture when the model
	// loads, their UVs moved into their place in it and their colours put in the vertex colours,
	// so every such part draws in one call (merged indices [0, m_AtlasIndexCount)) instead of one
	// call and one texture bind each. Parts that cannot join (no texture, see-through, UVs outside
	// 0..1, another texture format) still draw on their own.
	ID3D11ShaderResourceView* m_AtlasSrv = nullptr;
	UINT                  m_AtlasIndexCount = 0;
	std::vector<char>     m_InAtlas;          // per mesh
	bool BuildAtlas(std::vector<XMFLOAT4>& rect);   // per mesh: u0, v0, u scale, v scale (z = 0: not in it)
	void UploadBones();
	void SkinOnCpu();                         // the old per-vertex skinning into m_DeformVertex
	void FitToHeight();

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
	XMFLOAT4 m_Emission{ 0.0f, 0.0f, 0.0f, 0.0f };   // glow added after lighting (hurt flash); w stays 0
	XMFLOAT4 m_Tint{ 1.0f, 1.0f, 1.0f, 1.0f };       // see SetTint

	// Draw cache (built once after Load): each mesh's texture and colour, so Draw does no Assimp
	// material reads or texture-name lookups (they ran once per mesh per pass)
	struct MeshDraw
	{
		ID3D11ShaderResourceView* srv = nullptr;
		bool     hasTexture = false;    // the material names a texture (bind srv, even if missing)
		XMFLOAT4 diffuse{ 1.0f, 1.0f, 1.0f, 1.0f };
	};
	std::vector<MeshDraw> m_MeshDraw;
	void BuildDrawCache();
	bool m_Untextured = false;          // see SetUntextured

	// Update cache: every node's bone in a flat list, which channel of each clip drives it (found
	// by name once per clip, not per frame), and the node tree as parent indices
	struct BoneSlot
	{
		const std::string* name;
		BONE* bone;
		bool  upper;                    // above the spine (lower-body layer leaves it alone)
		bool  hips;                     // the hips bone (SetClipHipsTurn turns it)
	};
	std::vector<BoneSlot> m_BoneList;
	bool m_UpperFlagsSet = false;       // BoneSlot::upper filled in (the first time the layer runs)
	std::unordered_map<const aiAnimation*, std::vector<const aiNodeAnim*>> m_Channels;
	struct NodeSlot
	{
		BONE* bone;
		int   parent;                   // index in m_Nodes, -1 for the root
	};
	std::vector<NodeSlot> m_Nodes;      // depth first: a parent always comes before its children
	std::vector<aiMatrix4x4> m_NodeWorld;
	void BuildUpdateCache();
	const std::vector<const aiNodeAnim*>& Channels(const aiAnimation* anim);
	void AddNodes(const aiNode* node, int parent);

	// P4 lower-body layer: the legs and hips can play another clip (run) while the upper body
	// plays the main one (an attack), so you can swing while walking without the feet sliding
	std::string m_LowerClip;
	float m_LowerFrame = 0.0f;
	float m_LowerWeight = 0.0f;
	std::unordered_set<std::string> m_UpperBody;    // the spine and everything above it
	bool m_UpperBodyFound = false;
	void FindUpperBody(aiNode* node, bool upper);
	void SetIndices(unsigned int m, const std::vector<uint32_t>& indices);

	void CreateBone(aiNode* Node);
	void UpdateBoneMatrix(aiNode* Node, aiMatrix4x4 Matrix);

public:
	using Component::Component;

	// Moving hair: call before Load. Nothing changes if the model has no hanging hair.
	void SetHair(const HairSetup& Setup) { m_HairWanted = true; m_HairSetup = Setup; }
	// This model's share of the hair swing (times F1 > Hair > Swing amount): 1 = full, 0.5 = half
	void SetHairSwing(float Scale) { m_HairSwing = Scale; }
	// The owner's world matrix for this frame (before Update), so the hair feels the character
	// move and turn in the world, not only the animation. Without it only the animation moves it.
	void SetHairWorld(const XMMATRIX& World) { XMStoreFloat4x4(&m_HairWorld, World); m_HairHasWorld = true; }
	void ResetHair() { m_HairSimValid = false; }     // e.g. after a teleport
	bool HasHair() const { return m_HairReady; }
	int  GetHairVertexCount() const { return m_HairVertices; }
	// The simulated joints (root, middle, tip) in world space, for the F1 debug view
	bool GetHairJoints(XMFLOAT3 Out[3]) const
	{
		if (!m_HairReady || !m_HairSimValid) return false;
		for (int i = 0; i < 3; i++) Out[i] = m_HairPos[i];
		return true;
	}
	static HairPhysics& HairSettings() { static HairPhysics s; return s; }

	void Load( const char *FileName );
	void LoadAnimation( const char *FileName, const char *Name );
	// Loop = false: the clip plays once and then holds its last pose (attacks, hurt, throw).
	// Clips loop by default.
	void SetLoop(const char* Name, bool Loop) { if (Loop) m_NoLoop.erase(Name); else m_NoLoop.insert(Name); }
	// Glow added on top of the lighting (pointLitPS Material.Emission): hurt flash, i-frame pulse
	void SetEmission(float r, float g, float b) { m_Emission = XMFLOAT4(r, g, b, 0.0f); }
	// Multiplies every part's colour (1, 1, 1 = as modelled), e.g. a recoloured monster or a fade
	// toward black; the player never sets it
	void SetTint(float r, float g, float b) { m_Tint = XMFLOAT4(r, g, b, 1.0f); }
	// Passes whose pixel shader reads no texture or material (shadow depth, outline, flat
	// silhouette, stencil marks): Draw skips them, and with the merged buffer draws in one call
	void SetUntextured(bool untextured) { m_Untextured = untextured; }
	// P4: below the spine, blend toward clip Name at Frame by Weight (0 = off). Call before Update.
	void SetLowerLayer(const char* Name, float Frame, float Weight)
	{
		m_LowerClip = Name ? Name : ""; m_LowerFrame = Frame; m_LowerWeight = Weight;
	}
	// P4 bone socket: bone Name's pose after the last Update, in the model's own space (fit scale
	// applied, axes unit length), so Socket x owner world matrix puts a held item in the hand.
	// False if the model has no such bone.
	bool GetBoneMatrix(const char* Name, XMMATRIX& Socket) const;
	// P5: draw with another skinning vertex shader (same input as skinnedLitVS), e.g. the
	// outline. nullptr = the normal one. GPU skinning only.
	void SetSkinShaderOverride(ID3D11VertexShader* VS) { m_SkinVSOverride = VS; }
	void Uninit() override;
	void Update(const char* AnimationName1, float Frame1,
				const char* AnimationName2, float Frame2, float Blend);
	void Draw() override;

	// Make the model Height units tall (feet at y = 0), measured on its first pose.
	// Leaves the owner's m_Scale at 1, so swapping models needs no scale tuning.
	void SetTargetHeight(float Height) { m_TargetHeight = Height; m_FitDone = false; }
	// Extra turn of the whole skeleton about X (degrees), for rigs exported lying down (Tripo)
	void SetRootPitch(float Degrees) { if (Degrees != m_RootPitch) { m_RootPitch = Degrees; m_FitDone = false; } }
	// A clip from another rig on a model exported lying down (the Rogue's bow shot on the Mage):
	// turn that clip's hips by Degrees about X, as the model's own clips carry it (0 = off)
	void SetClipHipsTurn(const char* Name, float Degrees) { if (Degrees != 0.0f) m_HipsTurn[Name] = Degrees; else m_HipsTurn.erase(Name); }

	// Level of detail: draw Detail (0..1) of the model's triangles. Below 1 the model is
	// simplified (MeshSimplify) the first time, which takes a moment; after that any level
	// is quick. Vertices no triangle uses are not skinned, so it saves CPU time too.
	void SetDetail(float Detail);

	// GPU skinning: on by default; F1 can switch back to the CPU to compare
	static bool& GpuSkinning() { static bool on = true; return on; }
	bool UsesGpu() const { return m_GpuReady && GpuSkinning(); }
	int  GetSkinBoneCount() const { return (int)m_SkinBones.size(); }
	float GetDetail() const { return m_DetailLevel; }
	unsigned int GetTriangleCount() const;       // drawn now
	unsigned int GetFullTriangleCount() const;   // at detail 1
	unsigned int GetMinTriangleCount() const;    // lowest it can go (known after the first simplify)
};