// ModelCache.cpp (see ModelCache.h)

#include "main.h"
#include "renderer.h"
#include "ModelCache.h"
#include <algorithm>
#include <atomic>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>
#include <objbase.h>

namespace
{
    typedef std::pair<std::string, unsigned int> Key;      // file name, import flags
    std::multimap<Key, const aiScene*> g_Scenes;
    std::mutex g_Mutex;
    typedef std::pair<std::string, std::string> TexKey;    // model file, embedded texture name
    std::map<TexKey, ID3D11ShaderResourceView*> g_Textures;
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

void ModelCache::PreloadTextures(const char* fileName)
{
    const aiScene* scene = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_Mutex);
        auto found = g_Scenes.find(Key(fileName, kModelFlags));
        if (found != g_Scenes.end())
            scene = found->second;     // nobody takes it before the loading screen ends
    }
    if (!scene || scene->mNumTextures == 0)
        return;

    // Several threads, each taking the next texture: the PNG decodes are independent, and the
    // D3D11 device may create resources from any thread
    std::atomic<unsigned int> next(0);
    auto work = [&]()
    {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);      // WIC needs COM on this thread
        for (unsigned int i = next++; i < scene->mNumTextures; i = next++)
        {
            const aiTexture* t = scene->mTextures[i];
            if (t->mHeight != 0)
                continue;               // raw pixels, not a file in memory: AnimationModel handles it
            TexMetadata metadata;
            ScratchImage image;
            ID3D11ShaderResourceView* srv = nullptr;
            if (FAILED(LoadFromWICMemory(t->pcData, t->mWidth, WIC_FLAGS_NONE, &metadata, image)) ||
                FAILED(CreateShaderResourceView(Renderer::GetDevice(), image.GetImages(), image.GetImageCount(), metadata, &srv)))
                continue;
            std::lock_guard<std::mutex> lock(g_Mutex);
            ID3D11ShaderResourceView*& slot = g_Textures[TexKey(fileName, t->mFilename.C_Str())];
            if (slot)
                slot->Release();        // the same model preloaded twice: keep one
            slot = srv;
        }
        CoUninitialize();
    };
    const unsigned int cores = std::max(1u, std::thread::hardware_concurrency());
    const unsigned int count = std::min(std::min(cores, 8u), scene->mNumTextures);
    std::vector<std::thread> threads;
    for (unsigned int i = 1; i < count; i++)
        threads.emplace_back(work);
    work();                             // this thread helps too
    for (std::thread& t : threads)
        t.join();
}

ID3D11ShaderResourceView* ModelCache::TakeTexture(const char* fileName, const char* textureName)
{
    std::lock_guard<std::mutex> lock(g_Mutex);
    auto found = g_Textures.find(TexKey(fileName, textureName));
    if (found == g_Textures.end())
        return nullptr;
    ID3D11ShaderResourceView* srv = found->second;
    g_Textures.erase(found);
    return srv;
}

void ModelCache::Clear()
{
    std::lock_guard<std::mutex> lock(g_Mutex);
    for (auto& pair : g_Scenes)
        aiReleaseImport(pair.second);
    g_Scenes.clear();
    for (auto& pair : g_Textures)
        if (pair.second)
            pair.second->Release();
    g_Textures.clear();
}
