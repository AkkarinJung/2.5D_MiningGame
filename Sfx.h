#pragma once
// Sfx: short one-shot sound effects (hits, swings, mining) on XAudio2.
//
// Each sound is loaded once and gets a small pool of voices, so the same sound can overlap
// itself (several hits in one swing). Every play gets a slightly random pitch, so repeated
// sounds never drone. The same sound is not started again within kMinGap seconds: an area
// hit on six monsters plays one hit, not six stacked ones.
//
// The sounds in asset\Audio\sfx were generated procedurally for this game; replace any
// file with your own (16-bit PCM WAV) and it is used as is.

enum class SfxId
{
    Swing,          // melee whoosh
    SwingHeavy,     // slow weapons and the mining swing
    Hit,            // a weapon connects
    HitCrit,        // critical hit (hit + metal ring)
    Mine,           // pick on rock
    Break,          // a block crumbles
    Hurt,           // the player takes damage
    Kill,           // a monster dies
    Cast,           // a bolt leaves the hand
    Explosion,      // bombs (the existing explosion.wav)
    Count
};

namespace Sfx
{
    void Init();                    // after Audio::InitMaster
    void Uninit();                  // before Audio::UninitMaster
    // volume 0..1 (times the master SFX volume); pitch 1 = as recorded, +-pitchVariation random
    void Play(SfxId id, float volume = 1.0f, float pitchVariation = 0.08f, float pitch = 1.0f);
    float& Volume();                // master SFX volume, 0..1 (F1 Juice panel)
    bool& Enabled();
}
