	#include "main.h"
	#include "renderer.h"
	#include "animationModel.h"
	#include "ModelCache.h"
	#include <algorithm>
	#include <chrono>
	#include <cfloat>
	#include <cmath>
	#include <cstring>
	#include <fstream>
	#include <iterator>

	// Some exported models (Idle1.fbx) come out of the importer with every normal pointing
	// inward: the model then faces away from every light and shows only ambient light.
	// Compare each mesh's normals with its triangle winding and flip them if most disagree.
	static void FixInwardNormals(aiMesh* mesh)
	{
		if (!mesh->mNormals)
			return;

		unsigned int agree = 0, disagree = 0;
		for (unsigned int f = 0; f < mesh->mNumFaces; f++)
		{
			const aiFace& face = mesh->mFaces[f];
			if (face.mNumIndices != 3)
				continue;

			const unsigned int i0 = face.mIndices[0], i1 = face.mIndices[1], i2 = face.mIndices[2];
			const aiVector3D faceNormal = (mesh->mVertices[i1] - mesh->mVertices[i0]) ^
										  (mesh->mVertices[i2] - mesh->mVertices[i0]);   // ^ = cross
			const aiVector3D vertexNormal = mesh->mNormals[i0] + mesh->mNormals[i1] + mesh->mNormals[i2];

			if (faceNormal * vertexNormal >= 0.0f)   // * = dot
				agree++;
			else
				disagree++;
		}

		if (disagree > agree)
		{
			for (unsigned int v = 0; v < mesh->mNumVertices; v++)
				mesh->mNormals[v] = -mesh->mNormals[v];
		}
	}

	void AnimationModel::Draw()
	{
		// プリミティブトポロジ設定
		Renderer::GetDeviceContext()->IASetPrimitiveTopology(
			D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

		// GPU skinning: our own vertex shader and layout (the pixel shader stays as the caller
		// set it: pointLitPS in the main pass, none in the shadow passes), bone palette in b8
		const bool gpu = UsesGpu();
		if (gpu)
		{
			ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
			ctx->IASetInputLayout(m_SkinLayout);
			ctx->VSSetShader(m_SkinVSOverride ? m_SkinVSOverride : m_SkinVS, nullptr, 0);
			ctx->VSSetConstantBuffers(8, 1, &m_BoneBuffer);
		}

		ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
		if (m_MeshDraw.size() != m_AiScene->mNumMeshes)
			BuildDrawCache();

		// The whole model in one buffer (GPU path, full detail)?
		const bool merged = gpu && m_MergedVB && m_MergedIB && m_DetailLevel >= 0.999f;
		if (merged)
		{
			UINT stride = sizeof(VERTEX_SKIN), offset = 0;
			ctx->IASetVertexBuffers(0, 1, &m_MergedVB, &stride, &offset);
			ctx->IASetIndexBuffer(m_MergedIB, DXGI_FORMAT_R32_UINT, 0);
			if (m_Untextured)
			{
				ctx->DrawIndexed(m_MergedIndexCount, 0, 0);     // every part in one call
				return;
			}
		}

		// Material: set once, then again only when a mesh's colour or texture use differs
		MATERIAL material{};     // zeroed: the lit shader reads Emission (M7)
		// a part's colour times the tint (SetTint; 1, 1, 1 for the player)
		auto tinted = [this](const XMFLOAT4& c)
		{
			return XMFLOAT4(c.x * m_Tint.x, c.y * m_Tint.y, c.z * m_Tint.z, c.w);
		};
		material.Diffuse = tinted(XMFLOAT4(1.0f, 1.0f, 1.0f, 1.0f));
		material.Ambient = material.Diffuse;
		material.TextureEnable = true;
		material.Emission = m_Emission;     // w = 0: lit normally (1 would mean a camera-facing sprite)
		if (!m_Untextured)
			Renderer::SetMaterial(material);
		ID3D11ShaderResourceView* boundSrv = nullptr;
		bool srvSet = false;

		// the parts in the texture atlas: one call (their colours are in the vertex colours)
		const bool atlas = merged && m_AtlasSrv && m_AtlasIndexCount > 0 && !m_Untextured;
		if (atlas)
		{
			material.TextureEnable = true;
			material.Diffuse = material.Ambient = tinted(XMFLOAT4(1.0f, 1.0f, 1.0f, 1.0f));
			Renderer::SetMaterial(material);
			ctx->PSSetShaderResources(0, 1, &m_AtlasSrv);
			boundSrv = m_AtlasSrv;
			srvSet = true;
			ctx->DrawIndexed(m_AtlasIndexCount, 0, 0);
		}

		for (unsigned int m = 0; m < m_AiScene->mNumMeshes; m++)
		{
			if (atlas && m_InAtlas[m])
				continue;           // drawn above
			if (!m_Untextured)
			{
				const MeshDraw& d = m_MeshDraw[m];
				bool textureEnable = false;
				if (d.hasTexture)
				{
					if (!srvSet || d.srv != boundSrv)
					{
						ctx->PSSetShaderResources(0, 1, &d.srv);
						boundSrv = d.srv;
						srvSet = true;
					}
					textureEnable = d.srv != nullptr;
				}
				const XMFLOAT4 diffuse = tinted(d.diffuse);
				if (textureEnable != (material.TextureEnable != 0) ||
					memcmp(&diffuse, &material.Diffuse, sizeof(XMFLOAT4)) != 0)
				{
					material.TextureEnable = textureEnable;
					material.Diffuse = diffuse;
					material.Ambient = diffuse;
					Renderer::SetMaterial(material);
				}
			}

			if (merged)
			{
				if (m_MeshIndexCount[m] > 0)
					ctx->DrawIndexed(m_MeshIndexCount[m], m_MeshFirstIndex[m], 0);     // indices already offset
				continue;
			}

			// 頂点バッファ設定 (GPU: static skinned vertices; CPU: the buffers Update rewrote)
			UINT stride = gpu ? sizeof(VERTEX_SKIN) : sizeof(VERTEX_3D);
			UINT offset = 0;
			ctx->IASetVertexBuffers(0, 1, gpu ? &m_SkinVertexBuffer[m] : &m_VertexBuffer[m], &stride, &offset);

			// インデックスバッファ設定
			if (!m_IndexBuffer[m] || m_MeshDetail[m].indexCount == 0)
				continue;   // nothing left of this mesh at this level of detail
			ctx->IASetIndexBuffer(m_IndexBuffer[m], DXGI_FORMAT_R32_UINT, 0);
			ctx->DrawIndexed(m_MeshDetail[m].indexCount, 0, 0);
		}
	}

	// Each mesh's texture and colour, worked out once (the lookups Draw used to do every pass).
	// The material's path and the embedded texture's name are often written differently
	// (Mixamo / Tripo: "../../x.fbm/a.png" vs "/home/x.fbm/a.png", or "*0"), so look it up
	// exactly first, then by Assimp's own embedded-texture match (index or file name).
	void AnimationModel::BuildDrawCache()
	{
		m_MeshDraw.assign(m_AiScene->mNumMeshes, MeshDraw());
		for (unsigned int m = 0; m < m_AiScene->mNumMeshes; m++)
		{
			const aiMesh* mesh = m_AiScene->mMeshes[m];
			const aiMaterial* aimaterial = m_AiScene->mMaterials[mesh->mMaterialIndex];
			aiString texture;
			aiColor3D diffuse(1.0f, 1.0f, 1.0f);
			float opacity = 1.0f;
			aimaterial->GetTexture(aiTextureType_DIFFUSE, 0, &texture);
			aimaterial->Get(AI_MATKEY_COLOR_DIFFUSE, diffuse);
			aimaterial->Get(AI_MATKEY_OPACITY, opacity);

			MeshDraw& d = m_MeshDraw[m];
			d.diffuse = XMFLOAT4(diffuse.r, diffuse.g, diffuse.b, opacity);
			d.hasTexture = texture != aiString("");
			if (!d.hasTexture)
				continue;
			auto found = m_Texture.find(texture.data);
			if (found != m_Texture.end())
				d.srv = found->second;
			else
			{
				const aiTexture* embedded = m_AiScene->GetEmbeddedTexture(texture.C_Str());
				if (embedded)
				{
					auto byName = m_Texture.find(embedded->mFilename.data);
					if (byName != m_Texture.end())
						d.srv = byName->second;
				}
				if (!d.srv && m_AiScene->mNumTextures == 1 && !m_Texture.empty())
					d.srv = m_Texture.begin()->second;      // one texture in the file: it must be this one
			}
		}
	}

	void AnimationModel::Load(const char* FileName)
	{
		const std::string modelPath(FileName);

		// Already imported on the loading screen (ModelCache)? Then take that copy; else import now.
		m_AiScene = ModelCache::Take(FileName, ModelCache::kModelFlags);
		if (!m_AiScene)
			m_AiScene = aiImportFile(FileName, ModelCache::kModelFlags);
		assert(m_AiScene);

		for (unsigned int m = 0; m < m_AiScene->mNumMeshes; m++)
			FixInwardNormals(m_AiScene->mMeshes[m]);

		m_VertexBuffer = new ID3D11Buffer * [m_AiScene->mNumMeshes];
		m_IndexBuffer = new ID3D11Buffer * [m_AiScene->mNumMeshes];
		for (unsigned int m = 0; m < m_AiScene->mNumMeshes; m++)
			m_IndexBuffer[m] = nullptr;
		m_MeshDetail.clear();
		m_MeshDetail.resize(m_AiScene->mNumMeshes);
		m_DetailLevel = 1.0f;


		//変形後頂点配列生成
		m_DeformVertex = new std::vector<DEFORM_VERTEX>[m_AiScene->mNumMeshes];

		//再帰的にボーン生成
		CreateBone(m_AiScene->mRootNode);



		for (unsigned int m = 0; m < m_AiScene->mNumMeshes; m++)
		{
			aiMesh* mesh = m_AiScene->mMeshes[m];

			// 頂点バッファ生成
			{
				VERTEX_3D* vertex = new VERTEX_3D[mesh->mNumVertices];

				for (unsigned int v = 0; v < mesh->mNumVertices; v++)
				{
					vertex[v].Position = XMFLOAT3(mesh->mVertices[v].x, mesh->mVertices[v].y, mesh->mVertices[v].z);
					vertex[v].Normal = XMFLOAT3(mesh->mNormals[v].x, mesh->mNormals[v].y, mesh->mNormals[v].z);
					vertex[v].TexCoord = mesh->HasTextureCoords(0)     // a model without UVs must not crash
						? XMFLOAT2(mesh->mTextureCoords[0][v].x, mesh->mTextureCoords[0][v].y)
						: XMFLOAT2(0.0f, 0.0f);
					vertex[v].Diffuse = XMFLOAT4(1.0f, 1.0f, 1.0f, 1.0f);
				}

				D3D11_BUFFER_DESC bd;
				ZeroMemory(&bd, sizeof(bd));
				bd.Usage = D3D11_USAGE_DYNAMIC;
				bd.ByteWidth = sizeof(VERTEX_3D) * mesh->mNumVertices;
				bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
				bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;

				D3D11_SUBRESOURCE_DATA sd;
				ZeroMemory(&sd, sizeof(sd));
				sd.pSysMem = vertex;

				Renderer::GetDevice()->CreateBuffer(&bd, &sd,
					&m_VertexBuffer[m]);

				delete[] vertex;
			}


			// インデックスバッファ生成
			{
				std::vector<uint32_t>& index = m_MeshDetail[m].originalIndices;
				index.resize(mesh->mNumFaces * 3);

				for (unsigned int f = 0; f < mesh->mNumFaces; f++)
				{
					const aiFace* face = &mesh->mFaces[f];

					assert(face->mNumIndices == 3);

					index[f * 3 + 0] = face->mIndices[0];
					index[f * 3 + 1] = face->mIndices[1];
					index[f * 3 + 2] = face->mIndices[2];
				}

				SetIndices(m, index);
			}



			//変形後頂点データ初期化
			for (unsigned int v = 0; v < mesh->mNumVertices; v++)
			{
				DEFORM_VERTEX deformVertex;
				deformVertex.Position = mesh->mVertices[v];
				deformVertex.Normal = mesh->mNormals[v];
				deformVertex.BoneNum = 0;

				for (unsigned int b = 0; b < 4; b++)
				{
					deformVertex.BoneName[b] = "";
					deformVertex.BoneWeight[b] = 0.0f;
				}

				m_DeformVertex[m].push_back(deformVertex);
			}


			//ボーンデータ初期化
			for (unsigned int b = 0; b < mesh->mNumBones; b++)
			{
				aiBone* bone = mesh->mBones[b];

				m_Bone[bone->mName.C_Str()].OffsetMatrix = bone->mOffsetMatrix;

				//変形後頂点にボーンデータ格納
				for (unsigned int w = 0; w < bone->mNumWeights; w++)
				{
					aiVertexWeight weight = bone->mWeights[w];

					int num = m_DeformVertex[m][weight.mVertexId].BoneNum;

					m_DeformVertex[m][weight.mVertexId].BoneWeight[num] = weight.mWeight;
					m_DeformVertex[m][weight.mVertexId].BoneName[num] = bone->mName.C_Str();
					m_DeformVertex[m][weight.mVertexId].BoneNum++;

					assert(m_DeformVertex[m][weight.mVertexId].BoneNum <= 4);
				}
			}
		}

		// Moving hair: re-weight the hanging hair to two hair bones (before the pointers are cached
		// and the GPU buffers made, so both skinning paths see them)
		m_HairReady = false;
		if (m_HairWanted)
			SetupHair();

		// Cache each vertex's bone pointers once (unordered_map keeps element addresses stable)
		for (unsigned int m = 0; m < m_AiScene->mNumMeshes; m++)
			for (DEFORM_VERTEX& dv : m_DeformVertex[m])
				for (int b = 0; b < 4; b++)
					dv.Bone[b] = &m_Bone[dv.BoneName[b]];

		//テクスチャ読み込み
		for (unsigned int i = 0; i < m_AiScene->mNumTextures; i++)
		{
			aiTexture* aitexture = m_AiScene->mTextures[i];

			// decoded on the loading screen already (ModelCache::PreloadTextures)? else decode now
			ID3D11ShaderResourceView* texture = ModelCache::TakeTexture(FileName, aitexture->mFilename.data);
			if (texture)
			{
				m_Texture[aitexture->mFilename.data] = texture;
				continue;
			}

			// テクスチャ読み込み
			TexMetadata metadata;
			ScratchImage image;
			LoadFromWICMemory(aitexture->pcData, aitexture->mWidth, WIC_FLAGS_NONE, &metadata, image);
			CreateShaderResourceView(Renderer::GetDevice(), image.GetImages(), image.GetImageCount(), metadata, &texture);
			assert(texture);

			m_Texture[aitexture->mFilename.data] = texture;
		}

		CreateGpuSkinning();
	}



	void AnimationModel::LoadAnimation(const char* FileName, const char* Name)
	{

		const aiScene* scene = ModelCache::Take(FileName, ModelCache::kAnimationFlags);   // preloaded?
		if (!scene)
			scene = aiImportFile(FileName, ModelCache::kAnimationFlags);
		m_Animation[Name] = scene;
		assert(m_Animation[Name]);

	}


	void AnimationModel::CreateBone(aiNode* node)
	{
		BONE bone;

		m_Bone[node->mName.C_Str()] = bone;

		for (unsigned int n = 0; n < node->mNumChildren; n++)
		{
			CreateBone(node->mChildren[n]);
		}

	}


	void AnimationModel::Uninit()
	{
		for (unsigned int m = 0; m < m_AiScene->mNumMeshes; m++)
		{
			m_VertexBuffer[m]->Release();
			if (m_IndexBuffer[m])
				m_IndexBuffer[m]->Release();
		}

		delete[] m_VertexBuffer;
		delete[] m_IndexBuffer;

		if (m_SkinVertexBuffer)
		{
			for (unsigned int m = 0; m < m_AiScene->mNumMeshes; m++)
				if (m_SkinVertexBuffer[m])
					m_SkinVertexBuffer[m]->Release();
			delete[] m_SkinVertexBuffer;
			m_SkinVertexBuffer = nullptr;
		}
		if (m_BoneBuffer) { m_BoneBuffer->Release(); m_BoneBuffer = nullptr; }
		if (m_MergedVB)   { m_MergedVB->Release();   m_MergedVB = nullptr; }
		if (m_AtlasSrv)   { m_AtlasSrv->Release();   m_AtlasSrv = nullptr; }
		m_AtlasIndexCount = 0;
		if (m_MergedIB)   { m_MergedIB->Release();   m_MergedIB = nullptr; }
		m_MeshDraw.clear();
		if (m_SkinVS)     { m_SkinVS->Release();     m_SkinVS = nullptr; }
		if (m_SkinLayout) { m_SkinLayout->Release(); m_SkinLayout = nullptr; }
		m_GpuReady = false;

		delete[] m_DeformVertex;


		for (std::pair<const std::string, ID3D11ShaderResourceView*> pair : m_Texture)
		{
			pair.second->Release();
		}



		aiReleaseImport(m_AiScene);


		for (std::pair<const std::string, const aiScene*> pair : m_Animation)
		{
			aiReleaseImport(pair.second);
		}

	}





	// ---- Keyframe sampling (fix 1) ----
	// The game updates 60 times a second and Frame counts those updates (with a fraction when
	// a frame is drawn between two updates, for smooth animation at high frame rates). Turn that into the
	// animation's own time (ticks), so a clip plays at the speed it was made at whatever its
	// frame rate, and blend between the two keys around that time.
	static double AnimationTicks(const aiAnimation* animation, float frame)
	{
		const double ticksPerSecond = animation->mTicksPerSecond > 0.0 ? animation->mTicksPerSecond : 25.0;
		return (frame / 60.0) * ticksPerSecond;
	}

	// Loop the time over one channel's keys. Uses the channel's own last key (as the old
	// "frame % key count" did) so a wrong clip duration in the file cannot cut it short.
	template <typename KEY>
	static double LoopTicks(const KEY* keys, unsigned int count, double ticks)
	{
		if (count < 2)
			return 0.0;
		const double step = keys[1].mTime - keys[0].mTime;          // one key's length
		const double period = keys[count - 1].mTime + (step > 0.0 ? step : 0.0);
		return period > 0.0 ? fmod(ticks, period) : 0.0;
	}

	// Index of the last key at or before 'ticks', and how far (0..1) toward the next key
	template <typename KEY>
	static unsigned int FindKey(const KEY* keys, unsigned int count, double ticks, float& t)
	{
		t = 0.0f;
		if (count <= 1 || ticks <= keys[0].mTime)
			return 0;
		if (ticks >= keys[count - 1].mTime)
			return count - 1;

		unsigned int lo = 0, hi = count - 1;      // binary search: keys[lo] <= ticks < keys[hi]
		while (hi - lo > 1)
		{
			const unsigned int mid = (lo + hi) / 2;
			if (keys[mid].mTime <= ticks) lo = mid; else hi = mid;
		}
		const double span = keys[hi].mTime - keys[lo].mTime;
		t = span > 0.0 ? (float)((ticks - keys[lo].mTime) / span) : 0.0f;
		return lo;
	}

	// loop = false: a one-shot clip (attacks, hurt): before the first key it holds the first
	// pose, after the last key it holds the last one (FindKey clamps), instead of wrapping.
	static aiVector3D SampleVector(const aiVectorKey* keys, unsigned int count, double ticks, bool loop)
	{
		float t;
		const unsigned int k = FindKey(keys, count, loop ? LoopTicks(keys, count, ticks) : ticks, t);
		if (t <= 0.0f)
			return keys[k].mValue;
		return keys[k].mValue * (1.0f - t) + keys[k + 1].mValue * t;
	}

	static aiQuaternion SampleRotation(const aiQuatKey* keys, unsigned int count, double ticks, bool loop)
	{
		float t;
		const unsigned int k = FindKey(keys, count, loop ? LoopTicks(keys, count, ticks) : ticks, t);
		if (t <= 0.0f)
			return keys[k].mValue;
		aiQuaternion out;
		aiQuaternion::Interpolate(out, keys[k].mValue, keys[k + 1].mValue, t);
		return out.Normalize();
	}

	// One bone's pose in one animation. A bone the animation does not move stays at
	// identity, as before: the importer already folds each bone's pre-rotation into its
	// animated keys, so also applying the node's rest transform would apply it twice.
	static void SampleBone(const aiNodeAnim* nodeAnim, double ticks, bool loop, aiVector3D& pos, aiQuaternion& rot)
	{
		pos = aiVector3D(0.0f, 0.0f, 0.0f);
		rot = aiQuaternion();
		if (!nodeAnim)
			return;
		if (nodeAnim->mNumPositionKeys > 0)
			pos = SampleVector(nodeAnim->mPositionKeys, nodeAnim->mNumPositionKeys, ticks, loop);
		if (nodeAnim->mNumRotationKeys > 0)
			rot = SampleRotation(nodeAnim->mRotationKeys, nodeAnim->mNumRotationKeys, ticks, loop);
	}

	void AnimationModel::Update(const char* AnimationName1, float Frame1, const char* AnimationName2, float Frame2, float Blend)
	{
		if (m_Animation.count(AnimationName1) == 0)
			return;

		if (!m_Animation[AnimationName1]->HasAnimations())
			return;

		if (m_Animation.count(AnimationName2) == 0)
			return;

		if (!m_Animation[AnimationName2]->HasAnimations())
			return;

		//アニメーションデータからボーンマトリクス算出

		aiAnimation* animation1 = m_Animation[AnimationName1]->mAnimations[0];
		aiAnimation* animation2 = m_Animation[AnimationName2]->mAnimations[0];
		const double ticks1 = AnimationTicks(animation1, Frame1);
		const double ticks2 = AnimationTicks(animation2, Frame2);
		const bool loop1 = m_NoLoop.count(AnimationName1) == 0;
		const bool loop2 = m_NoLoop.count(AnimationName2) == 0;

		// P4 lower-body layer (legs keep running under an attack)
		aiAnimation* lower = nullptr;
		double lowerTicks = 0.0;
		bool lowerLoop = true;
		if (m_LowerWeight > 0.0f && m_Animation.count(m_LowerClip) && m_Animation[m_LowerClip]->HasAnimations())
		{
			if (!m_UpperBodyFound)
			{
				FindUpperBody(m_AiScene->mRootNode, false);
				m_UpperBodyFound = true;
			}
			lower = m_Animation[m_LowerClip]->mAnimations[0];
			lowerTicks = AnimationTicks(lower, m_LowerFrame);
			lowerLoop = m_NoLoop.count(m_LowerClip) == 0;
		}

		// Flat lists built once (rebuilt if the bone table ever grows); each clip's channels are
		// matched to the bones by name the first time the clip plays, not every frame
		if (m_BoneList.size() != m_Bone.size() || m_Nodes.empty())
			BuildUpdateCache();
		if (lower && !m_UpperFlagsSet)
		{
			for (BoneSlot& slot : m_BoneList)
				slot.upper = m_UpperBody.count(*slot.name) != 0;
			m_UpperFlagsSet = true;
		}
		const std::vector<const aiNodeAnim*>& channels1 = Channels(animation1);
		const std::vector<const aiNodeAnim*>& channels2 = Channels(animation2);
		const std::vector<const aiNodeAnim*>* channelsL = lower ? &Channels(lower) : nullptr;

		// Clips that need their hips turned (SetClipHipsTurn): the turn as a rotation, per layer
		struct HipsTurn { bool on = false; aiMatrix3x3 m; aiQuaternion q; };
		auto hipsTurn = [this](const char* name) {
			HipsTurn t;
			if (name && !m_HipsTurn.empty())
			{
				auto found = m_HipsTurn.find(name);
				if (found != m_HipsTurn.end())
				{
					aiMatrix4x4 m4;
					aiMatrix4x4::RotationX(found->second * (float)AI_MATH_PI / 180.0f, m4);
					t.on = true;
					t.m = aiMatrix3x3(m4);
					t.q = aiQuaternion(t.m);
				}
			}
			return t;
		};
		const HipsTurn turn1 = hipsTurn(AnimationName1);
		const HipsTurn turn2 = hipsTurn(AnimationName2);
		const HipsTurn turnL = hipsTurn(lower ? m_LowerClip.c_str() : nullptr);
		auto applyTurn = [](const HipsTurn& t, aiVector3D& pos, aiQuaternion& rot) {
			if (!t.on)
				return;
			rot = t.q * rot;
			pos = t.m * pos;
		};

		for (size_t i = 0; i < m_BoneList.size(); i++)
		{
			BoneSlot& slot = m_BoneList[i];
			aiVector3D pos1, pos2;
			aiQuaternion rot1, rot2;
			SampleBone(channels1[i], ticks1, loop1, pos1, rot1);
			SampleBone(channels2[i], ticks2, loop2, pos2, rot2);
			if (slot.hips)
			{
				applyTurn(turn1, pos1, rot1);
				applyTurn(turn2, pos2, rot2);
			}

			aiVector3D pos = pos1 * (1.0f - Blend) + pos2 * Blend;
			aiQuaternion rot;
			aiQuaternion::Interpolate(rot, rot1, rot2, Blend);

			if (channelsL && !slot.upper)
			{
				aiVector3D posL;
				aiQuaternion rotL;
				SampleBone((*channelsL)[i], lowerTicks, lowerLoop, posL, rotL);
				if (slot.hips)
					applyTurn(turnL, posL, rotL);
				pos = pos * (1.0f - m_LowerWeight) + posL * m_LowerWeight;
				aiQuaternion mixed;
				aiQuaternion::Interpolate(mixed, rot.Normalize(), rotL, m_LowerWeight);
				rot = mixed;
			}

			slot.bone->AnimationMatrix = aiMatrix4x4(aiVector3D(1.0f, 1.0f, 1.0f), rot.Normalize(), pos);
		}
			//再帰的にボーンマトリクスを更新 (the node tree as a flat list: a parent comes before its children)

			aiMatrix4x4 rootMatrix = aiMatrix4x4(aiVector3D(1.0f, 1.0f, 1.0f),
			aiQuaternion((float)AI_MATH_PI, 0.0f, 0.0f), aiVector3D(0.0f, 0.0f, 0.0f));
			if (m_RootPitch != 0.0f)
			{
				aiMatrix4x4 pitch;
				rootMatrix = rootMatrix * aiMatrix4x4::RotationX(m_RootPitch * (float)AI_MATH_PI / 180.0f, pitch);
			}

			for (size_t n = 0; n < m_Nodes.size(); n++)
			{
				const NodeSlot& node = m_Nodes[n];
				const aiMatrix4x4& parent = node.parent < 0 ? rootMatrix : m_NodeWorld[node.parent];
				m_NodeWorld[n] = parent * node.bone->AnimationMatrix;
				node.bone->World = m_NodeWorld[n];
				node.bone->Matrix = m_NodeWorld[n] * node.bone->OffsetMatrix;
			}

			// Moving hair: swing the hair bones from the head's new pose
			if (m_HairReady)
				UpdateHair();

			// GPU path: upload one matrix per bone; the vertex shader does the rest. The CPU still
			// skins the model once, the first time, to measure it for the auto-scale.
			const bool gpu = UsesGpu();
			if (!gpu || (m_TargetHeight > 0.0f && !m_FitDone))
			{
				SkinOnCpu();
				FitToHeight();
			}
			if (gpu)
			{
				UploadBones();
				return;
			}

			// 3) Write the vertex buffers (scaled; normals need no scaling)
			for (unsigned int n = 0; n < m_AiScene->mNumMeshes; n++)
			{
				aiMesh* mesh = m_AiScene->mMeshes[n];
				D3D11_MAPPED_SUBRESOURCE ms;
				Renderer::GetDeviceContext()->Map(m_VertexBuffer[n], 0,
					D3D11_MAP_WRITE_DISCARD, 0, &ms);

				VERTEX_3D* vertex = (VERTEX_3D*)ms.pData;

				const std::vector<char>& used = m_MeshDetail[n].used;
				for (unsigned int v = 0; v < mesh->mNumVertices; v++)
				{
					if (!used[v])
						continue;   // not drawn at this level of detail
					const DEFORM_VERTEX* deformVertex = &m_DeformVertex[n][v];

					vertex[v].Position.x = deformVertex->Position.x * m_FitScale;
					vertex[v].Position.y = deformVertex->Position.y * m_FitScale + m_FitOffsetY;
					vertex[v].Position.z = deformVertex->Position.z * m_FitScale;

					vertex[v].Normal.x = deformVertex->Normal.x;
					vertex[v].Normal.y = deformVertex->Normal.y;
					vertex[v].Normal.z = deformVertex->Normal.z;

					if (mesh->HasTextureCoords(0))
					{
						vertex[v].TexCoord.x = mesh->mTextureCoords[0][v].x;
						vertex[v].TexCoord.y = mesh->mTextureCoords[0][v].y;
					}
					else
						vertex[v].TexCoord = XMFLOAT2(0.0f, 0.0f);

					vertex[v].Diffuse = XMFLOAT4(1.0f, 1.0f, 1.0f, 1.0f);
				}
				Renderer::GetDeviceContext()->Unmap(m_VertexBuffer[n], 0);
			}

	}


	// CPU skinning: every used vertex moved by its bones into m_DeformVertex
	void AnimationModel::SkinOnCpu()
	{
		for (unsigned int n = 0; n < m_AiScene->mNumMeshes; n++)
		{
			aiMesh* mesh = m_AiScene->mMeshes[n];
			const std::vector<char>& used = m_MeshDetail[n].used;
			for (unsigned int v = 0; v < mesh->mNumVertices; v++)
			{
				if (!used[v])
					continue;   // removed by the level of detail: no need to skin it
				DEFORM_VERTEX* deformVertex = &m_DeformVertex[n][v];
				aiMatrix4x4 outMatrix;
				outMatrix = deformVertex->Bone[0]->Matrix * deformVertex->BoneWeight[0]
					+ deformVertex->Bone[1]->Matrix * deformVertex->BoneWeight[1]
					+ deformVertex->Bone[2]->Matrix * deformVertex->BoneWeight[2]
					+ deformVertex->Bone[3]->Matrix * deformVertex->BoneWeight[3];

				deformVertex->Position = mesh->mVertices[v];
				deformVertex->Position *= outMatrix;

				outMatrix.a4 = 0.0f;
				outMatrix.b4 = 0.0f;
				outMatrix.c4 = 0.0f;

				deformVertex->Normal = mesh->mNormals[v];
				deformVertex->Normal *= outMatrix;
			}
		}

	}

	// Auto-scale: the first time the model is posed, measure its height and pick the scale
	// that makes it m_TargetHeight tall, with its feet at y = 0
	void AnimationModel::FitToHeight()
	{
		if (m_TargetHeight > 0.0f && !m_FitDone)
		{
			float minY = FLT_MAX, maxY = -FLT_MAX;
			for (unsigned int n = 0; n < m_AiScene->mNumMeshes; n++)
				for (size_t v = 0; v < m_DeformVertex[n].size(); v++)
				{
					if (!m_MeshDetail[n].used[v])
						continue;
					minY = std::min(minY, m_DeformVertex[n][v].Position.y);
					maxY = std::max(maxY, m_DeformVertex[n][v].Position.y);
				}
			const float height = maxY - minY;
			if (height > 0.0f)
			{
				m_FitScale = m_TargetHeight / height;
				m_FitOffsetY = -minY * m_FitScale;
			}
			m_FitDone = true;
		}

	}

	// GPU skinning: one matrix per bone = auto-scale x pose x bind offset (Assimp's column-vector
	// convention; uploaded as is, the shader's mul(v, M) applies it)
	void AnimationModel::UploadBones()
	{
		static_assert(sizeof(aiMatrix4x4) == 64, "the bone palette expects 4x4 floats");
		static aiMatrix4x4 palette[kMaxSkinBones];
		aiMatrix4x4 fit;                                    // identity
		fit.a1 = fit.b2 = fit.c3 = m_FitScale;
		fit.b4 = m_FitOffsetY;
		for (size_t i = 0; i < m_SkinBones.size(); i++)
			palette[i] = fit * m_SkinBones[i]->Matrix;
		Renderer::GetDeviceContext()->UpdateSubresource(m_BoneBuffer, 0, nullptr, palette, 0, 0);
	}

	// GPU skinning setup, after Load: the bone palette, static vertex buffers with bone indices
	// and weights, the bone constant buffer, and skinnedLitVS with its input layout. Anything
	// missing (too many bones, shader file not found) leaves the model on the CPU path.
	// ---- Texture atlas (see m_AtlasSrv) ----
	// Which parts can join: a texture that loaded, solid (opacity 1), and every UV inside 0..1 (no
	// tiling: a part's whole texture becomes one rectangle of the atlas). Their textures (each once,
	// even if several parts share one) are packed on shelves, tallest first, with a 2-texel border
	// round each copied from its edge, so filtering at a rectangle's edge never picks up a neighbour.
	// The atlas is filled on the GPU (CopySubresourceRegion from the loaded textures): nothing is
	// decoded again. Only textures of the format most of them use (and one mip level) join.
	bool AnimationModel::BuildAtlas(std::vector<XMFLOAT4>& rect)
	{
		const unsigned int meshCount = m_AiScene->mNumMeshes;
		rect.assign(meshCount, XMFLOAT4(0.0f, 0.0f, 0.0f, 0.0f));
		m_InAtlas.assign(meshCount, 0);
		if (meshCount < 2)
			return false;
		if (m_MeshDraw.size() != meshCount)
			BuildDrawCache();

		struct Tile { ID3D11Texture2D* tex = nullptr; UINT w = 0, h = 0, x = 0, y = 0; DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN; };
		std::vector<Tile> tiles;
		std::vector<int> tileOf(meshCount, -1);
		std::unordered_map<ID3D11ShaderResourceView*, int> tileOfSrv;
		for (unsigned int m = 0; m < meshCount; m++)
		{
			const aiMesh* mesh = m_AiScene->mMeshes[m];
			const MeshDraw& d = m_MeshDraw[m];
			if (!d.hasTexture || !d.srv || d.diffuse.w < 0.999f || !mesh->HasTextureCoords(0))
				continue;
			bool inside = true;
			for (unsigned int v = 0; v < mesh->mNumVertices && inside; v++)
			{
				const aiVector3D& uv = mesh->mTextureCoords[0][v];
				inside = uv.x >= -0.001f && uv.x <= 1.001f && uv.y >= -0.001f && uv.y <= 1.001f;
			}
			if (!inside)
				continue;
			auto found = tileOfSrv.find(d.srv);
			if (found != tileOfSrv.end())
			{
				tileOf[m] = found->second;
				continue;
			}
			ID3D11Resource* resource = nullptr;
			d.srv->GetResource(&resource);
			ID3D11Texture2D* tex = nullptr;
			if (resource)
			{
				resource->QueryInterface(__uuidof(ID3D11Texture2D), (void**)&tex);
				resource->Release();
			}
			if (!tex)
				continue;
			D3D11_TEXTURE2D_DESC desc;
			tex->GetDesc(&desc);
			D3D11_SHADER_RESOURCE_VIEW_DESC view;
			d.srv->GetDesc(&view);
			if (desc.MipLevels != 1 || desc.ArraySize != 1 || desc.SampleDesc.Count != 1 ||
				view.Format != desc.Format || desc.Width > 2048 || desc.Height > 2048)
			{
				tex->Release();
				continue;
			}
			Tile tile;
			tile.tex = tex;                 // released at the end
			tile.w = desc.Width;
			tile.h = desc.Height;
			tile.format = desc.Format;
			tileOfSrv[d.srv] = (int)tiles.size();
			tileOf[m] = (int)tiles.size();
			tiles.push_back(tile);
		}

		// the format most of them use; the others stay out
		std::unordered_map<int, int> formatCount;
		for (const Tile& tile : tiles)
			formatCount[(int)tile.format]++;
		DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
		int best = 0;
		for (const auto& f : formatCount)
			if (f.second > best) { best = f.second; format = (DXGI_FORMAT)f.first; }
		int joining = 0;
		for (unsigned int m = 0; m < meshCount; m++)
			if (tileOf[m] >= 0 && tiles[tileOf[m]].format == format)
				joining++;

		bool ok = joining >= 2;
		const UINT border = 2;
		UINT atlasW = 0, atlasH = 0;
		if (ok)
		{
			// shelves: tallest first, left to right, a new shelf when the row is full; the width
			// is the smallest power of two that keeps the atlas no taller than it is wide
			std::vector<int> sorted;
			for (int i = 0; i < (int)tiles.size(); i++)
				if (tiles[i].format == format)
					sorted.push_back(i);
			std::stable_sort(sorted.begin(), sorted.end(), [&tiles](int a, int b) { return tiles[a].h > tiles[b].h; });
			ok = false;
			for (UINT width = 256; width <= 8192 && !ok; width *= 2)
			{
				UINT x = 0, y = 0, shelf = 0;
				bool fits = true;
				for (int i : sorted)
				{
					const UINT w = tiles[i].w + border * 2, h = tiles[i].h + border * 2;
					if (w > width) { fits = false; break; }
					if (x + w > width) { y += shelf; x = 0; shelf = 0; }
					tiles[i].x = x;
					tiles[i].y = y;
					x += w;
					shelf = std::max(shelf, h);
				}
				const UINT height = y + shelf;
				if (fits && height <= width)
				{
					atlasW = width;
					atlasH = std::max<UINT>(height, 1);
					ok = true;
				}
			}
		}

		ID3D11Texture2D* atlas = nullptr;
		if (ok)
		{
			D3D11_TEXTURE2D_DESC desc{};
			desc.Width = atlasW;
			desc.Height = atlasH;
			desc.MipLevels = 1;
			desc.ArraySize = 1;
			desc.Format = format;
			desc.SampleDesc.Count = 1;
			desc.Usage = D3D11_USAGE_DEFAULT;
			desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
			ok = SUCCEEDED(Renderer::GetDevice()->CreateTexture2D(&desc, nullptr, &atlas)) &&
			     SUCCEEDED(Renderer::GetDevice()->CreateShaderResourceView(atlas, nullptr, &m_AtlasSrv));
		}
		if (ok)
		{
			ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
			for (const Tile& tile : tiles)
			{
				if (tile.format != format)
					continue;
				const UINT x0 = tile.x + border, y0 = tile.y + border, w = tile.w, h = tile.h;
				ctx->CopySubresourceRegion(atlas, 0, x0, y0, 0, tile.tex, 0, nullptr);
				// the border: the edge rows and columns copied outwards, and the corner texels
				auto copy = [&](UINT sx, UINT sy, UINT sw, UINT sh, UINT dx, UINT dy)
				{
					const D3D11_BOX box = { sx, sy, 0, sx + sw, sy + sh, 1 };
					ctx->CopySubresourceRegion(atlas, 0, dx, dy, 0, tile.tex, 0, &box);
				};
				for (UINT g = 0; g < border; g++)
				{
					copy(0, 0, 1, h, tile.x + g, y0);                   // left
					copy(w - 1, 0, 1, h, x0 + w + g, y0);               // right
					copy(0, 0, w, 1, x0, tile.y + g);                   // top
					copy(0, h - 1, w, 1, x0, y0 + h + g);               // bottom
					for (UINT k = 0; k < border; k++)
					{
						copy(0, 0, 1, 1, tile.x + g, tile.y + k);
						copy(w - 1, 0, 1, 1, x0 + w + g, tile.y + k);
						copy(0, h - 1, 1, 1, tile.x + g, y0 + h + k);
						copy(w - 1, h - 1, 1, 1, x0 + w + g, y0 + h + k);
					}
				}
			}
			for (unsigned int m = 0; m < meshCount; m++)
			{
				if (tileOf[m] < 0 || tiles[tileOf[m]].format != format)
					continue;
				const Tile& tile = tiles[tileOf[m]];
				rect[m] = XMFLOAT4((float)(tile.x + border) / atlasW, (float)(tile.y + border) / atlasH,
				                   (float)tile.w / atlasW, (float)tile.h / atlasH);
				m_InAtlas[m] = 1;
			}
		}
		if (atlas)
			atlas->Release();               // the view keeps it
		for (Tile& tile : tiles)
			tile.tex->Release();
		if (!ok && m_AtlasSrv)
		{
			m_AtlasSrv->Release();
			m_AtlasSrv = nullptr;
		}
		if (!ok)
			m_InAtlas.assign(meshCount, 0);
		return ok;
	}

	void AnimationModel::CreateGpuSkinning()
	{
		ID3D11Device* device = Renderer::GetDevice();
		std::unordered_map<std::string, int> paletteIndex;
		m_SkinBones.clear();
		for (unsigned int m = 0; m < m_AiScene->mNumMeshes; m++)
		{
			const aiMesh* mesh = m_AiScene->mMeshes[m];
			for (unsigned int b = 0; b < mesh->mNumBones; b++)
			{
				const std::string name = mesh->mBones[b]->mName.C_Str();
				if (paletteIndex.count(name))
					continue;
				paletteIndex[name] = (int)m_SkinBones.size();
				m_SkinBones.push_back(&m_Bone[name]);
			}
		}
		if (m_HairReady)       // the hair bones are not in the file: add them to the palette by hand
			for (BONE* hairBone : m_HairBone)
				for (auto& pair : m_Bone)
					if (&pair.second == hairBone && !paletteIndex.count(pair.first))
					{
						paletteIndex[pair.first] = (int)m_SkinBones.size();
						m_SkinBones.push_back(hairBone);
					}
		if (m_SkinBones.empty() || (int)m_SkinBones.size() > kMaxSkinBones)
		{
			OutputDebugStringA("AnimationModel: no bones or more than 128: CPU skinning\n");
			return;
		}

		// Static vertex buffers: the bind pose plus up to 4 bone indices and weights per vertex
		m_SkinVertexBuffer = new ID3D11Buffer*[m_AiScene->mNumMeshes];
		std::vector<VERTEX_SKIN> mergedVertex;     // every mesh, one after another
		std::vector<uint32_t> mergedIndex;
		m_MeshFirstIndex.assign(m_AiScene->mNumMeshes, 0);
		m_MeshIndexCount.assign(m_AiScene->mNumMeshes, 0);
		m_MeshBaseVertex.assign(m_AiScene->mNumMeshes, 0);

		// the texture atlas, and the merged order: the parts in it first (one index range)
		std::vector<XMFLOAT4> atlasRect;
		const bool atlas = BuildAtlas(atlasRect);
		std::vector<unsigned int> order;
		for (int pass = 0; pass < 2; pass++)
			for (unsigned int m = 0; m < m_AiScene->mNumMeshes; m++)
				if ((atlas && m_InAtlas[m]) == (pass == 0))
					order.push_back(m);
		m_AtlasIndexCount = 0;
		for (unsigned int m : order)
		{
			const aiMesh* mesh = m_AiScene->mMeshes[m];
			std::vector<VERTEX_SKIN> vertex(mesh->mNumVertices);
			for (unsigned int v = 0; v < mesh->mNumVertices; v++)
			{
				DEFORM_VERTEX& dv = m_DeformVertex[m][v];
				VERTEX_SKIN& out = vertex[v];
				out.Position = XMFLOAT3(mesh->mVertices[v].x, mesh->mVertices[v].y, mesh->mVertices[v].z);
				out.Normal = XMFLOAT3(mesh->mNormals[v].x, mesh->mNormals[v].y, mesh->mNormals[v].z);
				out.Diffuse = XMFLOAT4(1.0f, 1.0f, 1.0f, 1.0f);
				out.TexCoord = mesh->HasTextureCoords(0)
					? XMFLOAT2(mesh->mTextureCoords[0][v].x, mesh->mTextureCoords[0][v].y)
					: XMFLOAT2(0.0f, 0.0f);
				for (int b = 0; b < 4; b++)
				{
					const bool used = b < dv.BoneNum && dv.BoneWeight[b] > 0.0f;
					dv.BoneIndex[b] = used ? paletteIndex[dv.BoneName[b]] : 0;
					out.BoneIndex[b] = (UINT)dv.BoneIndex[b];
					out.BoneWeight[b] = used ? dv.BoneWeight[b] : 0.0f;
				}
			}

			D3D11_BUFFER_DESC bd{};
			bd.Usage = D3D11_USAGE_IMMUTABLE;
			bd.ByteWidth = (UINT)(sizeof(VERTEX_SKIN) * vertex.size());
			bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
			D3D11_SUBRESOURCE_DATA sd{};
			sd.pSysMem = vertex.data();
			m_SkinVertexBuffer[m] = nullptr;
			device->CreateBuffer(&bd, &sd, &m_SkinVertexBuffer[m]);

			// the merged copy (each mesh's indices are offset by its first vertex below)
			const std::vector<uint32_t>& index = m_MeshDetail[m].originalIndices;
			m_MeshBaseVertex[m] = (INT)mergedVertex.size();
			m_MeshFirstIndex[m] = (UINT)mergedIndex.size();
			m_MeshIndexCount[m] = (UINT)index.size();
			if (atlas && m_InAtlas[m])
			{
				// the merged copy only: UVs into the part's place in the atlas, its colour baked in
				// (the per-mesh buffers above keep the originals for the other paths)
				const XMFLOAT4& r = atlasRect[m];
				const XMFLOAT4 colour = m_MeshDraw[m].diffuse;
				for (VERTEX_SKIN& v : vertex)
				{
					v.TexCoord = XMFLOAT2(r.x + std::min(1.0f, std::max(0.0f, v.TexCoord.x)) * r.z,
					                      r.y + std::min(1.0f, std::max(0.0f, v.TexCoord.y)) * r.w);
					v.Diffuse = colour;
				}
				m_AtlasIndexCount += (UINT)index.size();
			}
			mergedVertex.insert(mergedVertex.end(), vertex.begin(), vertex.end());
			mergedIndex.insert(mergedIndex.end(), index.begin(), index.end());
		}
		if (!mergedVertex.empty() && !mergedIndex.empty())
		{
			// one draw of every part = these indices with each mesh's vertices offset
			std::vector<uint32_t> flat(mergedIndex.size());
			for (unsigned int m = 0; m < m_AiScene->mNumMeshes; m++)
				for (UINT i = 0; i < m_MeshIndexCount[m]; i++)
					flat[m_MeshFirstIndex[m] + i] = mergedIndex[m_MeshFirstIndex[m] + i] + (uint32_t)m_MeshBaseVertex[m];
			D3D11_BUFFER_DESC bd{};
			bd.Usage = D3D11_USAGE_IMMUTABLE;
			bd.ByteWidth = (UINT)(sizeof(VERTEX_SKIN) * mergedVertex.size());
			bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
			D3D11_SUBRESOURCE_DATA sd{};
			sd.pSysMem = mergedVertex.data();
			device->CreateBuffer(&bd, &sd, &m_MergedVB);
			bd.ByteWidth = (UINT)(sizeof(uint32_t) * flat.size());
			bd.BindFlags = D3D11_BIND_INDEX_BUFFER;
			sd.pSysMem = flat.data();
			device->CreateBuffer(&bd, &sd, &m_MergedIB);
			m_MergedIndexCount = (UINT)flat.size();
		}

		// Bone palette constant buffer (b8)
		D3D11_BUFFER_DESC cb{};
		cb.Usage = D3D11_USAGE_DEFAULT;
		cb.ByteWidth = sizeof(aiMatrix4x4) * kMaxSkinBones;
		cb.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
		device->CreateBuffer(&cb, nullptr, &m_BoneBuffer);

		// The skinning vertex shader and its input layout
		std::ifstream file("shader\\skinnedLitVS.cso", std::ios::binary);
		if (!file)
		{
			OutputDebugStringA("shader\\skinnedLitVS.cso not found: CPU skinning\n");
			return;
		}
		const std::vector<char> code((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
		device->CreateVertexShader(code.data(), code.size(), nullptr, &m_SkinVS);
		const D3D11_INPUT_ELEMENT_DESC layout[] =
		{
			{ "POSITION",     0, DXGI_FORMAT_R32G32B32_FLOAT,    0, 0,  D3D11_INPUT_PER_VERTEX_DATA, 0 },
			{ "NORMAL",       0, DXGI_FORMAT_R32G32B32_FLOAT,    0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0 },
			{ "COLOR",        0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0 },
			{ "TEXCOORD",     0, DXGI_FORMAT_R32G32_FLOAT,       0, 40, D3D11_INPUT_PER_VERTEX_DATA, 0 },
			{ "BLENDINDICES", 0, DXGI_FORMAT_R32G32B32A32_UINT,  0, 48, D3D11_INPUT_PER_VERTEX_DATA, 0 },
			{ "BLENDWEIGHT",  0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 64, D3D11_INPUT_PER_VERTEX_DATA, 0 },
		};
		device->CreateInputLayout(layout, ARRAYSIZE(layout), code.data(), code.size(), &m_SkinLayout);

		m_GpuReady = m_SkinVS && m_SkinLayout && m_BoneBuffer;
	}


	// ---- Update cache (see animationModel.h)
	void AnimationModel::AddNodes(const aiNode* node, int parent)
	{
		const int index = (int)m_Nodes.size();
		m_Nodes.push_back({ &m_Bone[node->mName.C_Str()], parent });
		for (unsigned int n = 0; n < node->mNumChildren; n++)
			AddNodes(node->mChildren[n], index);
	}

	void AnimationModel::BuildUpdateCache()
	{
		m_Nodes.clear();
		AddNodes(m_AiScene->mRootNode, -1);         // may add bones: do it before the list
		m_NodeWorld.assign(m_Nodes.size(), aiMatrix4x4());
		m_BoneList.clear();
		m_BoneList.reserve(m_Bone.size());
		for (auto& pair : m_Bone)
			m_BoneList.push_back({ &pair.first, &pair.second, false, strstr(pair.first.c_str(), "Hips") != nullptr });
		m_Channels.clear();                         // indices changed
		m_UpperFlagsSet = false;
	}

	const std::vector<const aiNodeAnim*>& AnimationModel::Channels(const aiAnimation* anim)
	{
		auto found = m_Channels.find(anim);
		if (found != m_Channels.end() && found->second.size() == m_BoneList.size())
			return found->second;
		std::vector<const aiNodeAnim*>& list = m_Channels[anim];
		list.assign(m_BoneList.size(), nullptr);
		for (size_t i = 0; i < m_BoneList.size(); i++)
			for (unsigned int c = 0; c < anim->mNumChannels; c++)
				if (strcmp(anim->mChannels[c]->mNodeName.C_Str(), m_BoneList[i].name->c_str()) == 0)
				{
					list[i] = anim->mChannels[c];
					break;
				}
		return list;
	}

	void AnimationModel::UpdateBoneMatrix(aiNode* node, aiMatrix4x4 matrix)
	{
		BONE* bone = &m_Bone[node->mName.C_Str()];

		aiMatrix4x4 worldMatrix;
		worldMatrix = matrix * bone->AnimationMatrix;
		bone->World = worldMatrix;

		bone->Matrix = worldMatrix * bone->OffsetMatrix;
		for (unsigned int n = 0; n < node->mNumChildren; n++)
		{
			UpdateBoneMatrix(node->mChildren[n], worldMatrix);
		}
	}


	// P4: the upper body is the first node named "...Spine..." (in a Mixamo rig the importer's
	// Spine helper node) and everything under it; the hips and legs are the lower body
	void AnimationModel::FindUpperBody(aiNode* node, bool upper)
	{
		if (!upper && strstr(node->mName.C_Str(), "Spine"))
			upper = true;
		if (upper)
			m_UpperBody.insert(node->mName.C_Str());
		for (unsigned int n = 0; n < node->mNumChildren; n++)
			FindUpperBody(node->mChildren[n], upper);
	}

	// P4 bone socket. Assimp matrices are column-vector (translation in a4/b4/c4); DirectX
	// uses row vectors, so the axes go in as rows. Axes are normalized so a held item keeps
	// its own size whatever the model's import scale.
	bool AnimationModel::GetBoneMatrix(const char* Name, XMMATRIX& Socket) const
	{
		auto it = m_Bone.find(Name);
		if (it == m_Bone.end())
			return false;
		const aiMatrix4x4& m = it->second.World;
		XMVECTOR x = XMVector3Normalize(XMVectorSet(m.a1, m.b1, m.c1, 0.0f));
		XMVECTOR y = XMVector3Normalize(XMVectorSet(m.a2, m.b2, m.c2, 0.0f));
		XMVECTOR z = XMVector3Normalize(XMVectorSet(m.a3, m.b3, m.c3, 0.0f));
		XMVECTOR p = XMVectorSet(m.a4 * m_FitScale, m.b4 * m_FitScale + m_FitOffsetY, m.c4 * m_FitScale, 1.0f);
		Socket.r[0] = x;
		Socket.r[1] = y;
		Socket.r[2] = z;
		Socket.r[3] = p;
		return true;
	}

	// ---- Level of detail ----

	// Upload an index list for mesh m and note which vertices it uses
	void AnimationModel::SetIndices(unsigned int m, const std::vector<uint32_t>& indices)
	{
		if (m_IndexBuffer[m])
		{
			m_IndexBuffer[m]->Release();
			m_IndexBuffer[m] = nullptr;
		}

		MeshDetail& detail = m_MeshDetail[m];
		detail.indexCount = (unsigned int)indices.size();
		detail.used.assign(m_AiScene->mMeshes[m]->mNumVertices, 0);
		for (uint32_t i : indices)
			detail.used[i] = 1;

		if (indices.empty())
			return;

		D3D11_BUFFER_DESC bd;
		ZeroMemory(&bd, sizeof(bd));
		bd.Usage = D3D11_USAGE_DEFAULT;
		bd.ByteWidth = (UINT)(sizeof(uint32_t) * indices.size());
		bd.BindFlags = D3D11_BIND_INDEX_BUFFER;
		bd.CPUAccessFlags = 0;

		D3D11_SUBRESOURCE_DATA sd;
		ZeroMemory(&sd, sizeof(sd));
		sd.pSysMem = indices.data();

		Renderer::GetDevice()->CreateBuffer(&bd, &sd, &m_IndexBuffer[m]);
	}

	void AnimationModel::SetDetail(float Detail)
	{
		Detail = std::max(0.0f, std::min(1.0f, Detail));
		m_DetailLevel = Detail;

		for (unsigned int m = 0; m < m_AiScene->mNumMeshes; m++)
		{
			MeshDetail& detail = m_MeshDetail[m];
			if (Detail >= 0.999f)
			{
				SetIndices(m, detail.originalIndices);
				continue;
			}

			// First time below full detail: simplify this mesh all the way down once and
			// remember every step, so any later level is a quick replay
			if (!detail.progressive.Built())
			{
				const aiMesh* mesh = m_AiScene->mMeshes[m];
				std::vector<MeshSimplify::Vec3> positions(mesh->mNumVertices);
				std::vector<MeshSimplify::Skin> skin(mesh->mNumVertices);
				for (unsigned int v = 0; v < mesh->mNumVertices; v++)
				{
					positions[v] = { mesh->mVertices[v].x, mesh->mVertices[v].y, mesh->mVertices[v].z };
					const DEFORM_VERTEX& dv = m_DeformVertex[m][v];
					for (int b = 0; b < 4; b++)
					{
						skin[v].bone[b] = (uint64_t)(uintptr_t)dv.Bone[b];
						skin[v].weight[b] = dv.BoneWeight[b];
					}
				}
				detail.progressive.Build(positions.data(), skin.data(), mesh->mNumVertices,
					detail.originalIndices);
			}

			const size_t target = (size_t)(Detail * (float)detail.progressive.MaxTriangles() + 0.5f);
			SetIndices(m, detail.progressive.Indices(target));
		}
	}

	unsigned int AnimationModel::GetTriangleCount() const
	{
		unsigned int count = 0;
		for (const MeshDetail& detail : m_MeshDetail)
			count += detail.indexCount / 3;
		return count;
	}

	unsigned int AnimationModel::GetFullTriangleCount() const
	{
		unsigned int count = 0;
		for (const MeshDetail& detail : m_MeshDetail)
			count += (unsigned int)(detail.originalIndices.size() / 3);
		return count;
	}

	unsigned int AnimationModel::GetMinTriangleCount() const
	{
		unsigned int count = 0;
		for (const MeshDetail& detail : m_MeshDetail)
			count += (unsigned int)(detail.progressive.Built()
				? detail.progressive.MinTriangles() : detail.originalIndices.size() / 3);
		return count;
	}

	// ---- Moving hair (see HairSetup in animationModel.h) ----
	//
	// SetupHair, once in Load:
	//  1. "Up" is from the feet to the head (the vertices weighted to the foot and head bones), so
	//     it works whatever axes the file was exported with.
	//  2. Candidates are vertices weighted to the head that sit below rootHeight. They are joined
	//     into connected parts (triangle edges, and vertices at the same position, since UV seams
	//     split the mesh into many pieces). A part that hangs at least minDrop below the root is
	//     hair; the chin and short side locks hang less and stay on the head.
	//  3. Down the hair, the head's weight moves over to the two hair bones: the top stays on the
	//     head, the middle follows the first hair bone and the tip the second.
	//  4. The three joints (root, middle, tip) are the middles of the hair at those heights.
	//
	// UpdateHair, every Update: the middle and tip are particles on springs pulled toward where
	// the modelled hair would be. The root is pinned to the head. Then each hair bone is the
	// head's matrix turned about its joint by the swing the particles made.

	namespace
	{
		struct UnionFind
		{
			std::vector<int> parent;
			explicit UnionFind(size_t n) : parent(n) { for (size_t i = 0; i < n; i++) parent[i] = (int)i; }
			int Find(int a)
			{
				while (parent[a] != a) { parent[a] = parent[parent[a]]; a = parent[a]; }
				return a;
			}
			void Unite(int a, int b) { a = Find(a); b = Find(b); if (a != b) parent[a] = b; }
		};

		struct CellKey
		{
			long long x, y, z;
			bool operator==(const CellKey& o) const { return x == o.x && y == o.y && z == o.z; }
		};
		struct CellHash
		{
			size_t operator()(const CellKey& k) const
			{
				return (size_t)(k.x * 73856093LL) ^ (size_t)(k.y * 19349663LL) ^ (size_t)(k.z * 83492791LL);
			}
		};

		float Smooth01(float a, float b, float x)
		{
			const float t = std::max(0.0f, std::min(1.0f, (x - a) / (b - a)));
			return t * t * (3.0f - 2.0f * t);
		}

		void CollectNodeNames(const aiNode* node, std::unordered_set<std::string>& out)
		{
			out.insert(node->mName.C_Str());
			for (unsigned int n = 0; n < node->mNumChildren; n++)
				CollectNodeNames(node->mChildren[n], out);
		}

		// The rotation that turns direction a into direction b (Assimp types)
		aiQuaternion RotationBetween(aiVector3D a, aiVector3D b)
		{
			const float la = a.Length(), lb = b.Length();
			if (la < 1e-8f || lb < 1e-8f)
				return aiQuaternion();
			a /= la;
			b /= lb;
			const aiVector3D axis = a ^ b;
			const float s = axis.Length();
			if (s < 1e-6f)
				return aiQuaternion();      // already lined up (opposite never happens: the swing is limited)
			return aiQuaternion(axis / s, atan2f(s, a * b));
		}

		// Matrix that turns about point p: T(p) * R * T(-p) (column vectors, as Assimp)
		aiMatrix4x4 RotateAbout(const aiVector3D& p, const aiQuaternion& q)
		{
			return aiMatrix4x4(aiVector3D(1.0f, 1.0f, 1.0f), q, p - q.Rotate(p));
		}

		// Turn v by the rotation that takes direction 'from' to direction 'to' (DirectXMath)
		XMVECTOR RotateLike(XMVECTOR v, XMVECTOR from, XMVECTOR to)
		{
			from = XMVector3Normalize(from);
			to = XMVector3Normalize(to);
			const XMVECTOR axis = XMVector3Cross(from, to);
			const float s = XMVectorGetX(XMVector3Length(axis));
			if (s < 1e-6f)
				return v;
			const float angle = atan2f(s, XMVectorGetX(XMVector3Dot(from, to)));
			return XMVector3Rotate(v, XMQuaternionRotationAxis(XMVectorScale(axis, 1.0f / s), angle));
		}

		// dir (unit), at most maxAngle radians away from ref (unit)
		XMVECTOR LimitAngle(XMVECTOR dir, XMVECTOR ref, float maxAngle)
		{
			const float c = std::max(-1.0f, std::min(1.0f, XMVectorGetX(XMVector3Dot(dir, ref))));
			if (acosf(c) <= maxAngle)
				return dir;
			const XMVECTOR axis = XMVector3Cross(ref, dir);
			const float s = XMVectorGetX(XMVector3Length(axis));
			if (s < 1e-6f)
				return ref;
			return XMVector3Rotate(ref, XMQuaternionRotationAxis(XMVectorScale(axis, 1.0f / s), maxAngle));
		}

		const char* const kHairBoneName[2] = { "hair:root", "hair:tip" };
	}

	void AnimationModel::SetupHair()
	{
		const aiNode* headNode = m_AiScene->mRootNode->FindNode(m_HairSetup.headBone);
		if (!headNode)
		{
			OutputDebugStringA("AnimationModel: hair: no head bone, the hair stays still\n");
			return;
		}
		std::unordered_set<std::string> headNames;
		CollectNodeNames(headNode, headNames);

		// Every vertex of every mesh in one list
		const unsigned int meshCount = m_AiScene->mNumMeshes;
		std::vector<int> first(meshCount + 1, 0);
		for (unsigned int m = 0; m < meshCount; m++)
			first[m + 1] = first[m] + (int)m_AiScene->mMeshes[m]->mNumVertices;
		const int total = first[meshCount];
		if (total == 0)
			return;

		// 1. Head weight per vertex, and "up" (feet to head)
		std::vector<float> headWeight(total, 0.0f);
		aiVector3D headSum(0.0f, 0.0f, 0.0f), footSum(0.0f, 0.0f, 0.0f);
		float headTotal = 0.0f, footTotal = 0.0f;
		for (unsigned int m = 0; m < meshCount; m++)
			for (unsigned int v = 0; v < m_AiScene->mMeshes[m]->mNumVertices; v++)
			{
				const DEFORM_VERTEX& dv = m_DeformVertex[m][v];
				const aiVector3D& p = m_AiScene->mMeshes[m]->mVertices[v];
				float hw = 0.0f, fw = 0.0f;
				for (int b = 0; b < dv.BoneNum; b++)
				{
					if (headNames.count(dv.BoneName[b]))
						hw += dv.BoneWeight[b];
					else if (dv.BoneName[b].find("Foot") != std::string::npos || dv.BoneName[b].find("Toe") != std::string::npos)
						fw += dv.BoneWeight[b];
				}
				headWeight[first[m] + v] = hw;
				headSum += p * hw;  headTotal += hw;
				footSum += p * fw;  footTotal += fw;
			}
		if (headTotal <= 0.0f)
			return;
		aiVector3D up(0.0f, 1.0f, 0.0f);
		if (footTotal > 0.0f)
		{
			const aiVector3D d = headSum / headTotal - footSum / footTotal;
			if (d.Length() > 1e-6f)
				up = d / d.Length();
		}

		std::vector<float> height(total);
		float lo = FLT_MAX, hi = -FLT_MAX;
		for (unsigned int m = 0; m < meshCount; m++)
			for (unsigned int v = 0; v < m_AiScene->mMeshes[m]->mNumVertices; v++)
			{
				const float h = m_AiScene->mMeshes[m]->mVertices[v] * up;
				height[first[m] + v] = h;
				lo = std::min(lo, h);
				hi = std::max(hi, h);
			}
		const float modelHeight = hi - lo;
		if (modelHeight <= 0.0f)
			return;
		const float root = lo + m_HairSetup.rootHeight * modelHeight;

		// 2. Candidates, joined into connected parts
		std::vector<char> candidate(total, 0);
		for (int i = 0; i < total; i++)
			candidate[i] = headWeight[i] > 0.5f && height[i] < root;

		UnionFind parts(total);
		const float cell = modelHeight * 0.0005f;     // vertices this close are the same point
		std::unordered_map<CellKey, int, CellHash> welded;
		for (unsigned int m = 0; m < meshCount; m++)
		{
			const aiMesh* mesh = m_AiScene->mMeshes[m];
			for (unsigned int v = 0; v < mesh->mNumVertices; v++)
			{
				const int i = first[m] + v;
				if (!candidate[i])
					continue;
				const aiVector3D& p = mesh->mVertices[v];
				const CellKey key{ (long long)floorf(p.x / cell), (long long)floorf(p.y / cell), (long long)floorf(p.z / cell) };
				auto found = welded.find(key);
				if (found == welded.end())
					welded[key] = i;
				else
					parts.Unite(i, found->second);
			}
			const std::vector<uint32_t>& index = m_MeshDetail[m].originalIndices;
			for (size_t t = 0; t + 2 < index.size(); t += 3)
				for (int e = 0; e < 3; e++)
				{
					const int a = first[m] + (int)index[t + e];
					const int b = first[m] + (int)index[t + (e + 1) % 3];
					if (candidate[a] && candidate[b])
						parts.Unite(a, b);
				}
		}
		std::unordered_map<int, float> lowest;     // part -> its lowest point
		for (int i = 0; i < total; i++)
			if (candidate[i])
			{
				const int r = parts.Find(i);
				auto found = lowest.find(r);
				if (found == lowest.end() || height[i] < found->second)
					lowest[r] = height[i];
			}
		std::vector<char> hair(total, 0);
		int hairCount = 0;
		float tip = root;
		for (int i = 0; i < total; i++)
			if (candidate[i] && lowest[parts.Find(i)] < root - m_HairSetup.minDrop * modelHeight)
			{
				hair[i] = 1;
				hairCount++;
				tip = std::min(tip, height[i]);
			}
		const float span = root - tip;
		if (hairCount == 0 || span <= 0.0f)
		{
			OutputDebugStringA("AnimationModel: hair: no hanging hair found, the hair stays still\n");
			return;
		}

		// 4. Joints: the middle of the hair near the root, halfway down and at the tip
		std::vector<float> along(total, 0.0f);     // 0 at the root .. 1 at the tip
		for (int i = 0; i < total; i++)
			if (hair[i])
				along[i] = std::min(1.0f, (root - height[i]) / span);
		auto bandMiddle = [&](float from, float to, aiVector3D& out)
		{
			aiVector3D sum(0.0f, 0.0f, 0.0f);
			int n = 0;
			for (unsigned int m = 0; m < meshCount; m++)
				for (unsigned int v = 0; v < m_AiScene->mMeshes[m]->mNumVertices; v++)
				{
					const int i = first[m] + v;
					if (hair[i] && along[i] >= from && along[i] <= to)
					{
						sum += m_AiScene->mMeshes[m]->mVertices[v];
						n++;
					}
				}
			if (n > 0)
				out = sum / (float)n;
			return n > 0;
		};
		if (!(bandMiddle(0.0f, 0.12f, m_HairJoint[0]) || bandMiddle(0.0f, 0.3f, m_HairJoint[0])) ||
			!(bandMiddle(0.4f, 0.6f, m_HairJoint[1]) || bandMiddle(0.25f, 0.75f, m_HairJoint[1])) ||
			!(bandMiddle(0.85f, 1.0f, m_HairJoint[2]) || bandMiddle(0.6f, 1.0f, m_HairJoint[2])))
			return;
		const float segment = (m_HairJoint[1] - m_HairJoint[0]).Length();
		if (segment <= 0.0f || (m_HairJoint[2] - m_HairJoint[1]).Length() <= 0.0f)
			return;

		// The hair bones (not in the file: posed by UpdateHair, not by the node tree)
		for (int b = 0; b < 2; b++)
		{
			m_Bone[kHairBoneName[b]] = BONE();
			m_HairBone[b] = &m_Bone[kHairBoneName[b]];
		}
		m_HairHead = &m_Bone[m_HairSetup.headBone];

		// 3. Hand the head's weight down the hair over to the hair bones
		for (unsigned int m = 0; m < meshCount; m++)
			for (unsigned int v = 0; v < m_AiScene->mMeshes[m]->mNumVertices; v++)
			{
				const int i = first[m] + v;
				if (!hair[i])
					continue;
				DEFORM_VERTEX& dv = m_DeformVertex[m][v];
				std::vector<std::pair<std::string, float>> weights;
				float head = 0.0f;
				for (int b = 0; b < dv.BoneNum; b++)
				{
					if (headNames.count(dv.BoneName[b]))
						head += dv.BoneWeight[b];
					else
						weights.push_back({ dv.BoneName[b], dv.BoneWeight[b] });
				}
				const float off = Smooth01(0.0f, 0.35f, along[i]);     // how much leaves the head
				const float toTip = Smooth01(0.3f, 0.9f, along[i]);    // of that, how much is on the tip bone
				weights.push_back({ m_HairSetup.headBone, head * (1.0f - off) });
				weights.push_back({ kHairBoneName[0], head * off * (1.0f - toTip) });
				weights.push_back({ kHairBoneName[1], head * off * toTip });
				weights.erase(std::remove_if(weights.begin(), weights.end(),
					[](const std::pair<std::string, float>& w) { return w.second <= 1e-4f; }), weights.end());
				std::sort(weights.begin(), weights.end(),
					[](const std::pair<std::string, float>& a, const std::pair<std::string, float>& b) { return a.second > b.second; });
				if (weights.size() > 4)
					weights.resize(4);
				float sum = 0.0f;
				for (const auto& w : weights)
					sum += w.second;
				dv.BoneNum = (int)weights.size();
				for (int b = 0; b < 4; b++)
				{
					const bool used = b < dv.BoneNum && sum > 0.0f;
					dv.BoneName[b] = used ? weights[b].first : "";
					dv.BoneWeight[b] = used ? weights[b].second / sum : 0.0f;
				}
			}

		// The body sphere: around the body bone, just inside the modelled hair
		m_HairBody = nullptr;
		m_HairBodyRatio = 0.0f;
		bool bodyIsSkinned = false;
		for (unsigned int m = 0; m < meshCount && !bodyIsSkinned; m++)
			for (unsigned int b = 0; b < m_AiScene->mMeshes[m]->mNumBones; b++)
				if (strcmp(m_AiScene->mMeshes[m]->mBones[b]->mName.C_Str(), m_HairSetup.bodyBone) == 0)
				{
					bodyIsSkinned = true;
					break;
				}
		if (bodyIsSkinned)
		{
			BONE& body = m_Bone[m_HairSetup.bodyBone];
			aiMatrix4x4 bind = body.OffsetMatrix;
			bind.Inverse();                            // the bone's place in the bind pose
			const aiVector3D centre(bind.a4, bind.b4, bind.c4);
			const float radius = 0.9f * std::min((m_HairJoint[1] - centre).Length(), (m_HairJoint[2] - centre).Length());
			m_HairBody = &body;
			m_HairBodyRatio = radius / segment;
		}

		m_HairReady = true;
		m_HairVertices = hairCount;
		m_HairSimValid = false;
		char line[128];
		snprintf(line, sizeof(line), "AnimationModel: hair: %d vertices move\n", hairCount);
		OutputDebugStringA(line);
	}

	void AnimationModel::HairAtRest()
	{
		m_HairBone[0]->Matrix = m_HairHead->Matrix;
		m_HairBone[1]->Matrix = m_HairHead->Matrix;
		m_HairSimValid = false;
	}

	void AnimationModel::UpdateHair()
	{
		const HairPhysics& hp = HairSettings();
		if (!hp.enabled || hp.amount * m_HairSwing <= 0.0f || (m_TargetHeight > 0.0f && !m_FitDone))
		{
			HairAtRest();       // also the first pose, which is measured for the auto-scale
			return;
		}

		// Real time since the last Update (drawn frames, not game updates: Update runs from Draw)
		const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
		float dt = m_HairSimValid ? (float)(now - m_HairLastTime) : 0.0f;
		m_HairLastTime = now;
		if (dt > 0.25f)
		{
			m_HairSimValid = false;     // a long stall (loading, a breakpoint): start again at rest
			dt = 0.0f;
		}
		dt = std::min(dt, 1.0f / 20.0f);

		// Where the modelled hair is this frame: model space (before the auto-scale) and world
		const aiMatrix4x4& head = m_HairHead->Matrix;
		const XMMATRIX world = m_HairHasWorld ? XMLoadFloat4x4(&m_HairWorld) : XMMatrixIdentity();
		auto toWorld = [&](const aiVector3D& p)
		{
			return XMVector3TransformCoord(XMVectorSet(p.x * m_FitScale, p.y * m_FitScale + m_FitOffsetY, p.z * m_FitScale, 1.0f), world);
		};
		aiVector3D restModel[3];
		XMVECTOR rest[3];
		for (int i = 0; i < 3; i++)
		{
			restModel[i] = head * m_HairJoint[i];
			rest[i] = toWorld(restModel[i]);
		}
		const float length[2] =
		{
			XMVectorGetX(XMVector3Length(XMVectorSubtract(rest[1], rest[0]))),
			XMVectorGetX(XMVector3Length(XMVectorSubtract(rest[2], rest[1]))),
		};
		if (length[0] < 1e-5f || length[1] < 1e-5f)
		{
			HairAtRest();
			return;
		}

		// A teleport (new floor, respawn): start again at rest instead of whipping across the map
		if (m_HairSimValid &&
			XMVectorGetX(XMVector3Length(XMVectorSubtract(rest[0], XMLoadFloat3(&m_HairPrevTarget[0])))) > 1.0f)
			m_HairSimValid = false;
		if (!m_HairSimValid)
		{
			for (int i = 0; i < 3; i++)
			{
				XMStoreFloat3(&m_HairPos[i], rest[i]);
				XMStoreFloat3(&m_HairPrevTarget[i], rest[i]);
				m_HairVel[i] = XMFLOAT3(0.0f, 0.0f, 0.0f);
			}
			m_HairSimValid = true;
			dt = 0.0f;
		}

		// How fast the modelled hair itself moves (the damping works against swinging relative to it)
		XMVECTOR restVel[3];
		for (int i = 0; i < 3; i++)
		{
			restVel[i] = dt > 0.0f ? XMVectorScale(XMVectorSubtract(rest[i], XMLoadFloat3(&m_HairPrevTarget[i])), 1.0f / dt)
								   : XMVectorZero();
			XMStoreFloat3(&m_HairPrevTarget[i], rest[i]);
		}

		if (dt > 0.0f)
		{
			XMVECTOR x[3], v[3];
			for (int i = 0; i < 3; i++)
			{
				x[i] = XMLoadFloat3(&m_HairPos[i]);
				v[i] = XMLoadFloat3(&m_HairVel[i]);
			}

			const bool collide = hp.collide && m_HairBody;
			XMVECTOR bodyCentre = XMVectorZero();
			float bodyRadius = 0.0f;
			if (collide)
			{
				const aiMatrix4x4& w = m_HairBody->World;
				bodyCentre = toWorld(aiVector3D(w.a4, w.b4, w.c4));
				bodyRadius = m_HairBodyRatio * length[0];
			}

			m_HairClock += dt;
			const float gust = hp.wind * (0.6f * sinf(m_HairClock * 1.3f) + 0.4f * sinf(m_HairClock * 3.1f + 1.0f));
			const XMVECTOR wind = XMVectorSet(0.8f * gust, 0.0f, 0.6f * gust, 0.0f);
			const XMVECTOR gravity = XMVectorSet(0.0f, -hp.gravity, 0.0f, 0.0f);
			const float maxAngle = XMConvertToRadians(hp.maxAngle);

			// Small fixed steps keep the springs steady at any frame rate
			const int steps = std::max(1, std::min(8, (int)ceilf(dt * 120.0f)));
			const float h = dt / (float)steps;
			const XMVECTOR rootFrom = x[0];
			for (int s = 0; s < steps; s++)
			{
				x[0] = XMVectorLerp(rootFrom, rest[0], (float)(s + 1) / (float)steps);    // pinned to the head
				for (int i = 1; i < 3; i++)
				{
					// Where this joint would be if it kept its modelled shape from its (swinging) parent
					const XMVECTOR restSegment = XMVectorSubtract(rest[i], rest[i - 1]);
					const XMVECTOR target = i == 1
						? XMVectorAdd(x[0], restSegment)
						: XMVectorAdd(x[1], RotateLike(restSegment, XMVectorSubtract(rest[1], rest[0]), XMVectorSubtract(x[1], x[0])));

					const float k = hp.stiffness * (i == 1 ? 1.0f : 0.7f);     // the tip is a little looser
					XMVECTOR acc = XMVectorScale(XMVectorSubtract(target, x[i]), k);
					acc = XMVectorSubtract(acc, XMVectorScale(XMVectorSubtract(v[i], restVel[i]), hp.damping));
					acc = XMVectorSubtract(acc, XMVectorScale(v[i], hp.drag));
					acc = XMVectorAdd(acc, gravity);
					acc = XMVectorAdd(acc, XMVectorScale(wind, i == 1 ? 0.6f : 1.0f));

					const XMVECTOR start = x[i];
					v[i] = XMVectorAdd(v[i], XMVectorScale(acc, h));
					x[i] = XMVectorAdd(x[i], XMVectorScale(v[i], h));

					// Keep the segment its length, within maxAngle of its modelled direction, and
					// outside the body
					XMVECTOR dir = XMVectorSubtract(x[i], x[i - 1]);
					dir = XMVectorGetX(XMVector3LengthSq(dir)) > 1e-12f ? XMVector3Normalize(dir) : XMVector3Normalize(restSegment);
					dir = LimitAngle(dir, XMVector3Normalize(XMVectorSubtract(target, x[i - 1])), maxAngle);
					x[i] = XMVectorAdd(x[i - 1], XMVectorScale(dir, length[i - 1]));
					if (collide)
					{
						const XMVECTOR away = XMVectorSubtract(x[i], bodyCentre);
						const float d = XMVectorGetX(XMVector3Length(away));
						if (d < bodyRadius && d > 1e-6f)
						{
							x[i] = XMVectorAdd(bodyCentre, XMVectorScale(away, bodyRadius / d));
							dir = XMVector3Normalize(XMVectorSubtract(x[i], x[i - 1]));
							x[i] = XMVectorAdd(x[i - 1], XMVectorScale(dir, length[i - 1]));
						}
					}
					v[i] = XMVectorScale(XMVectorSubtract(x[i], start), 1.0f / h);
				}
			}
			for (int i = 0; i < 3; i++)
			{
				XMStoreFloat3(&m_HairPos[i], x[i]);
				XMStoreFloat3(&m_HairVel[i], v[i]);
			}
		}

		// The swing, back in model space: each hair bone = the head turned about its joint
		const XMMATRIX toModel = XMMatrixInverse(nullptr, world);
		auto modelDir = [&](int i)
		{
			XMFLOAT3 d;
			XMStoreFloat3(&d, XMVector3Normalize(XMVector3TransformNormal(
				XMVectorSubtract(XMLoadFloat3(&m_HairPos[i]), XMLoadFloat3(&m_HairPos[i - 1])), toModel)));
			return aiVector3D(d.x, d.y, d.z);    // the auto-scale is uniform: directions are the same
		};
		const float amount = std::min(1.0f, hp.amount * m_HairSwing);
		aiQuaternion swing1, swing2;
		aiQuaternion::Interpolate(swing1, aiQuaternion(), RotationBetween(restModel[1] - restModel[0], modelDir(1)), amount);
		const aiMatrix4x4 bone1 = RotateAbout(restModel[0], swing1) * head;
		const aiVector3D middle = restModel[0] + swing1.Rotate(restModel[1] - restModel[0]);
		aiQuaternion::Interpolate(swing2, aiQuaternion(), RotationBetween(swing1.Rotate(restModel[2] - restModel[1]), modelDir(2)), amount);
		m_HairBone[0]->Matrix = bone1;
		m_HairBone[1]->Matrix = RotateAbout(middle, swing2) * bone1;
	}
