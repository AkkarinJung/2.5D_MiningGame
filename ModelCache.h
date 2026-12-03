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

#include "assimp/cimport.h"
#include "assimp/scene.h"
#include "assimp/postprocess.h"

namespace ModelCache
{
    // Flags AnimationModel uses, so preloads match its requests exactly
    const unsigned int kModelFlags = aiProcessPreset_TargetRealtime_MaxQuality | aiProcess_ConvertToLeftHanded;
    const unsigned int kAnimationFlags = aiProcess_ConvertToLeftHanded;

    void Preload(const char* fileName, unsigned int flags);
    const aiScene* Take(const char* fileName, unsigned int flags);     // nullptr if not preloaded
    void Clear();
}
