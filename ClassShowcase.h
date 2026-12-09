#pragma once
// ClassShowcase: the four heroes in 3D on the class select screen, one above each class card.
//
// Each class's own skinned model (CharacterData.h) stands on a stone pedestal holding its weapon,
// drawn like the player in the game (toon shading, inverted-hull outline, GPU skinning) under the
// town's sun and a coloured light on each hero. The hero under the mouse
// (or whose card the mouse is over) turns to face you and plays its flourish; the one you choose
// swings its attack. ClassSelect tells it where the cards are every update (SetLayout), so each
// hero stands exactly over its card at any resolution and UI scale.
//
// The camera, the heroes' places and their size are worked out from the screen layout: the feet
// sit just above the card window's top edge and each hero is centred over its column.
// It changes the lighting, shadow and fog settings for this screen and puts them back in Uninit.
// Kept cheap: no shadow passes (a contact shadow is baked into each pedestal top), no hair
// physics, and the idle heroes are posed on alternate frames.
// Needs main.h included first.

#include "GameObject.h"
#include "Lighting.h"
#include "ShadowMap.h"
#include <vector>
#include <cstdint>

class AnimationModel;
class ModelRenderer;

class ClassShowcase : public GameObject
{
public:
    static void LoadAssets();       // Loading screen thread: preload the four models and clips

    void Init() override;
    void Uninit() override;
    void Update() override;
    void Draw() override;
    void DrawShadow() override;

    // Screen pixels: the card window's left edge and width (4 equal columns) and its top edge
    void SetLayout(float left, float width, float top);
    void SetHover(int index) { m_Hover = index; }       // -1: none
    void SetChosen(int index) { m_Chosen = index; }
    // The hero (0..3) drawn under a screen point, -1 if none (clicking a hero chooses it)
    int HeroAt(float x, float y) const;

private:
    static const int kHeroes = 4;
    struct Hero
    {
        AnimationModel* model = nullptr;
        ModelRenderer* weapon = nullptr;
        int clipA = 0, clipB = 0;           // crossfade from A to B (kIdle / kPose / kSwing)
        float timeA = 0.0f, timeB = 0.0f;   // seconds into each clip
        float blend = 1.0f;
        float yaw = 3.14159f;               // facing the camera
        float glow = 0.0f;                  // 0..1, rises while hovered
        float x = 0.0f;                     // place on the row (world)
        bool posed = false;                 // has a pose (Pose may skip an idle hero for a frame)
        float idlePose = 1.0f;              // how much that pose is the idle clip (idleWeaponRot)
    };
    Hero m_Heroes[kHeroes];
    int m_Hover = -1, m_Chosen = -1, m_LastHover = -1;
    float m_Clock = 0.0f;

    // layout (screen pixels) and the camera and scale worked out from it
    float m_Left = 0.0f, m_Width = 1.0f, m_Top = 1.0f;
    float m_EyeY = 1.0f, m_Scale = 1.0f;
    float m_Fov = 0.0f;

    // shaders and states, as the player's
    ID3D11VertexShader* m_LitVS = nullptr;
    ID3D11InputLayout* m_LitLayout = nullptr;
    ID3D11PixelShader* m_LitPS = nullptr;
    ID3D11PixelShader* m_CharacterPS = nullptr;
    ID3D11PixelShader* m_FlatPS = nullptr;
    ID3D11VertexShader* m_OutlineVS = nullptr;
    ID3D11VertexShader* m_StaticOutlineVS = nullptr;
    ID3D11Buffer* m_CharacterBuffer = nullptr;
    ID3D11RasterizerState* m_CullFront = nullptr;

    // the pedestal (made in code): stone, and a ring round its top that glows in the class colour
    ID3D11Buffer* m_PedestalVB = nullptr;
    UINT m_PedestalCount = 0;
    ID3D11Buffer* m_RingVB = nullptr;
    UINT m_RingCount = 0;

    Lighting::Settings m_SavedLighting;
    ShadowMap::Settings m_SavedShadow;
    float m_SavedClear[4] = {};

    unsigned m_PoseFrame = 0;            // Pose calls: the idle heroes take turns
    void Pose();
    void Play(int i, int clip);
    XMMATRIX HeroMatrix(int i) const;
    bool WeaponMatrix(int i, XMMATRIX& out) const;
    void SetCamera() const;
    void UploadCharacterBuffer(int i, const float flat[4]);
    void DrawHero(int i, bool shadowPass);
    void DrawPedestals(bool shadowPass);
};
