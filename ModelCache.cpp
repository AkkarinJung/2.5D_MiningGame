// ModelCache.cpp (see ModelCache.h)

#include "ModelCache.h"
#include <map>
#include <mutex>
#include <string>
#include <utility>

namespace
{
    typedef std::pair<std::string, unsigned int> Key;      // file name, import flags
    std::multimap<Key, const aiScene*> g_Scenes;
    std::mutex g_Mutex;
}

void ModelCache::Preload(const char* fileName, unsigned int flags)
{
    // Import outside the lock: this is the slow part, and other preloads may run meanwhile
    const aiScene* scene = aiImportFile(fileName, flags);
    if (!scene)
        return;             // Take returns nullptr and the model imports it itself (and asserts there)
    std::lock_guard<std::mutex> lock(g_Mutex);
    g_Scenes.insert(std::make_pair(Key(fileName, flags), scene));
}

const aiScene* ModelCache::Take(const char* fileName, unsigned int flags)
{
    std::lock_guard<std::mutex> lock(g_Mutex);
    auto found = g_Scenes.find(Key(fileName, flags));
    if (found == g_Scenes.end())
        return nullptr;
    const aiScene* scene = found->second;
    g_Scenes.erase(found);
    return scene;
}

void ModelCache::Clear()
{
    std::lock_guard<std::mutex> lock(g_Mutex);
    for (auto& pair : g_Scenes)
        aiReleaseImport(pair.second);
    g_Scenes.clear();
}
