// Sfx.cpp (see Sfx.h)

#include "main.h"
#include "audio.h"
#include "Sfx.h"
#include <chrono>
#include <cstdio>
#include <cstring>
#include <random>
#include <vector>

namespace
{
    const int kVoices = 4;              // per sound: how many copies can overlap
    const double kMinGap = 0.035;       // seconds before the same sound may start again

    const char* const kFiles[(int)SfxId::Count] =
    {
        "asset\\Audio\\sfx\\swing.wav",
        "asset\\Audio\\sfx\\swing_heavy.wav",
        "asset\\Audio\\sfx\\hit.wav",
        "asset\\Audio\\sfx\\hit_crit.wav",
        "asset\\Audio\\sfx\\mine.wav",
        "asset\\Audio\\sfx\\break.wav",
        "asset\\Audio\\sfx\\hurt.wav",
        "asset\\Audio\\sfx\\kill.wav",
        "asset\\Audio\\sfx\\cast.wav",
        "asset\\Audio\\explosion.wav",
    };

    struct Sound
    {
        WAVEFORMATEX format{};
        std::vector<BYTE> data;
        IXAudio2SourceVoice* voice[kVoices] = {};
        int next = 0;                   // round robin when every voice is busy
        double lastPlay = -1.0;
    };

    Sound g_Sounds[(int)SfxId::Count];
    float g_Volume = 0.8f;
    bool g_Enabled = true;
    std::mt19937 g_Rng(99);

    double Now()
    {
        using namespace std::chrono;
        return duration<double>(steady_clock::now().time_since_epoch()).count();
    }

    // Minimal RIFF/WAVE reader: the "fmt " and "data" chunks of a PCM file
    bool LoadWav(const char* fileName, Sound& s)
    {
        FILE* f = nullptr;
        if (fopen_s(&f, fileName, "rb") != 0 || !f)
            return false;
        char id[4];
        uint32_t size = 0;
        bool haveFormat = false, haveData = false;
        if (fread(id, 1, 4, f) != 4 || memcmp(id, "RIFF", 4) != 0 || fread(&size, 4, 1, f) != 1 ||
            fread(id, 1, 4, f) != 4 || memcmp(id, "WAVE", 4) != 0)
        {
            fclose(f);
            return false;
        }
        while (fread(id, 1, 4, f) == 4 && fread(&size, 4, 1, f) == 1)
        {
            if (memcmp(id, "fmt ", 4) == 0)
            {
                std::vector<BYTE> fmt(size);
                if (fread(fmt.data(), 1, size, f) != size)
                    break;
                memset(&s.format, 0, sizeof(s.format));
                memcpy(&s.format, fmt.data(), std::min<size_t>(size, sizeof(PCMWAVEFORMAT)));
                s.format.cbSize = 0;
                haveFormat = true;
            }
            else if (memcmp(id, "data", 4) == 0)
            {
                s.data.resize(size);
                haveData = fread(s.data.data(), 1, size, f) == size;
            }
            else
                fseek(f, (long)size, SEEK_CUR);
            if (size & 1)
                fseek(f, 1, SEEK_CUR);  // chunks are padded to an even size
            if (haveFormat && haveData)
                break;
        }
        fclose(f);
        return haveFormat && haveData && s.format.wFormatTag == WAVE_FORMAT_PCM;
    }
}

void Sfx::Init()
{
    IXAudio2* xaudio = Audio::GetXAudio();
    if (!xaudio)
        return;
    for (int i = 0; i < (int)SfxId::Count; i++)
    {
        Sound& s = g_Sounds[i];
        if (!LoadWav(kFiles[i], s))
            continue;                   // a missing file is just silent
        for (int v = 0; v < kVoices; v++)
            xaudio->CreateSourceVoice(&s.voice[v], &s.format, 0, 2.0f);     // pitch up to 2x
    }
}

void Sfx::Uninit()
{
    for (Sound& s : g_Sounds)
    {
        for (IXAudio2SourceVoice*& v : s.voice)
            if (v)
            {
                v->Stop();
                v->DestroyVoice();
                v = nullptr;
            }
        s.data.clear();
    }
}

void Sfx::Play(SfxId id, float volume, float pitchVariation, float pitch)
{
    if (!g_Enabled || g_Volume <= 0.0f || id >= SfxId::Count)
        return;
    Sound& s = g_Sounds[(int)id];
    if (s.data.empty())
        return;
    const double now = Now();
    if (now - s.lastPlay < kMinGap)
        return;
    s.lastPlay = now;

    // A free voice, else the one that started longest ago
    IXAudio2SourceVoice* voice = nullptr;
    for (int k = 0; k < kVoices && !voice; k++)
    {
        IXAudio2SourceVoice* v = s.voice[(s.next + k) % kVoices];
        if (!v)
            continue;
        XAUDIO2_VOICE_STATE state;
        v->GetState(&state, XAUDIO2_VOICE_NOSAMPLESPLAYED);
        if (state.BuffersQueued == 0)
            voice = v;
    }
    if (!voice)
    {
        voice = s.voice[s.next];
        if (!voice)
            return;
        voice->Stop();
        voice->FlushSourceBuffers();
    }
    s.next = (s.next + 1) % kVoices;

    XAUDIO2_BUFFER buffer{};
    buffer.AudioBytes = (UINT32)s.data.size();
    buffer.pAudioData = s.data.data();
    buffer.Flags = XAUDIO2_END_OF_STREAM;
    const float random = std::uniform_real_distribution<float>(-pitchVariation, pitchVariation)(g_Rng);
    voice->SetFrequencyRatio(std::max(0.5f, std::min(2.0f, pitch * (1.0f + random))));
    voice->SetVolume(volume * g_Volume);
    voice->SubmitSourceBuffer(&buffer);
    voice->Start();
}

float& Sfx::Volume() { return g_Volume; }
bool& Sfx::Enabled() { return g_Enabled; }
