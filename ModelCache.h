#pragma once
// ModelCache: Assimp imports done ahead of time (on the loading screen's worker thread).
//
// Importing an FBX (aiImportFile) is the slow part of starting a run and touches no Direct3D,
// so it can run on another thread. Preload() imports a file and keeps the scene; when
// AnimationModel::Load / LoadAnimation later asks for the same file with the same flags,
// Take() hands it over (the model then owns it and releases it as before). Anything never
// taken is released by Clear().
//
// Preload and Take are thread-safe. The same file can be preloaded more than once (the
// player loads Neutral_Idle.fbx as its model and as two clips): each Take uses up one copy.
//
// PreloadTextures() also turns a preloaded model's embedded textures into GPU textures on the
// worker (decoding 50 PNGs is what made the black screen after the loading spinner), several
// at once. AnimationModel::Load takes each with TakeTexture and only decodes what is missing.

#include "assimp/cimport.h"
#include "assimp/scene.h"
#include "assimp/postprocess.h"

struct ID3D11ShaderResourceView;

namespace ModelCache
{
    // Flags AnimationModel uses, so preloads match its requests exactly
    const unsigned int kModelFlags = aiProcessPreset_TargetRealtime_MaxQuality | aiProcess_ConvertToLeftHanded;
    const unsigned int kAnimationFlags = aiProcess_ConvertToLeftHanded;

    void Preload(const char* fileName, unsigned int flags);
    const aiScene* Take(const char* fileName, unsigned int flags);     // nullptr if not preloaded
    // After Preload(fileName, kModelFlags): decode its embedded textures and create them on the GPU
    void PreloadTextures(const char* fileName);
    // The texture PreloadTextures made for (model file, embedded texture name); the caller owns it.
    // nullptr if it was not preloaded.
    ID3D11ShaderResourceView* TakeTexture(const char* fileName, const char* textureName);
    void Clear();                       // also releases textures nobody took
}
