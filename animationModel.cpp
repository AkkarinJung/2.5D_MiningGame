	#include "main.h"
	#include "renderer.h"
	#include "animationModel.h"
	#include "ModelCache.h"
	#include <algorithm>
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
		material.Diffuse = XMFLOAT4(1.0f, 1.0f, 1.0f, 1.0f);
		material.Ambient = material.Diffuse;
		material.TextureEnable = true;
		material.Emission = m_Emission;     // w = 0: lit normally (1 would mean a camera-facing sprite)
		if (!m_Untextured)
			Renderer::SetMaterial(material);
		ID3D11ShaderResourceView* boundSrv = nullptr;
		bool srvSet = false;

		for (unsigned int m = 0; m < m_AiScene->mNumMeshes; m++)
		{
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
				if (textureEnable != (material.TextureEnable != 0) ||
					memcmp(&d.diffuse, &material.Diffuse, sizeof(XMFLOAT4)) != 0)
				{
					material.TextureEnable = textureEnable;
					material.Diffuse = d.diffuse;
					material.Ambient = d.diffuse;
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

		for (size_t i = 0; i < m_BoneList.size(); i++)
		{
			BoneSlot& slot = m_BoneList[i];
			aiVector3D pos1, pos2;
			aiQuaternion rot1, rot2;
			SampleBone(channels1[i], ticks1, loop1, pos1, rot1);
			SampleBone(channels2[i], ticks2, loop2, pos2, rot2);

			aiVector3D pos = pos1 * (1.0f - Blend) + pos2 * Blend;
			aiQuaternion rot;
			aiQuaternion::Interpolate(rot, rot1, rot2, Blend);

			if (channelsL && !slot.upper)
			{
				aiVector3D posL;
				aiQuaternion rotL;
				SampleBone((*channelsL)[i], lowerTicks, lowerLoop, posL, rotL);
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

			for (size_t n = 0; n < m_Nodes.size(); n++)
			{
				const NodeSlot& node = m_Nodes[n];
				const aiMatrix4x4& parent = node.parent < 0 ? rootMatrix : m_NodeWorld[node.parent];
				m_NodeWorld[n] = parent * node.bone->AnimationMatrix;
				node.bone->World = m_NodeWorld[n];
				node.bone->Matrix = m_NodeWorld[n] * node.bone->OffsetMatrix;
			}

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
		for (unsigned int m = 0; m < m_AiScene->mNumMeshes; m++)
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
			m_BoneList.push_back({ &pair.first, &pair.second, false });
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
