#include "main.h"
#include "manager.h"
#include "renderer.h"
#include "Camera.h"
#include "Player.h"
#include "input.h"
#include "GameState.h"
#include "PostFX.h"
#include <cmath>
#include <algorithm>

namespace
{
    const float kMaxShake = 0.45f;      // tiles of offset at trauma 1
    const float kMaxRoll = 0.035f;      // radians of roll at trauma 1 (about 2 degrees)
    const float kTraumaDecay = 1.4f;    // trauma lost per second (a full shake lasts ~0.7 s)
    const float kShakeSpeed = 13.0f;    // how fast the noise wanders (Hz-ish)
    const float kKickOmega = 25.0f;     // kick spring: critically damped, peaks after 1/omega s
    const float kIntroZoom = 0.6f;      // boss intro: camera distance while on the boss (x normal)
    const float kIntroSlide = 0.5f;     // boss intro: seconds to slide over, and to slide back

    // Smooth noise in -1..1: three sines at unrelated frequencies. Unlike cos(t * 100) sampled
    // at 60 Hz (which jumps almost randomly each update), this moves smoothly, so the shake
    // reads as a camera being knocked, not as jitter.
    float Noise(float seed, float t)
    {
        return 0.55f * sinf(t * 1.00f + seed) + 0.30f * sinf(t * 2.31f + seed * 1.7f) +
               0.15f * sinf(t * 4.13f + seed * 2.9f);
    }
}

void Camera::AddShake(float amount)
{
    if (amount <= 0.0f)
        return;
    // amplitude = kMaxShake * trauma^2, and amplitudes add up
    m_Trauma = std::min(1.0f, sqrtf(m_Trauma * m_Trauma + amount / kMaxShake));
}

void Camera::Kick(float dirX, float dirZ, float amount)
{
    const float len = sqrtf(dirX * dirX + dirZ * dirZ);
    if (len < 0.0001f || amount <= 0.0f)
        return;
    // A critically damped spring started with speed v0 peaks at v0 / (omega * e): pick v0 so
    // the peak is amount tiles
    const float v0 = amount * kKickOmega * 2.71828f;
    m_KickVelocity += Vector3(dirX / len * v0, 0.0f, dirZ / len * v0);
}

void Camera::FocusBoss(float x, float z)
{
    m_FocusX = x;
    m_FocusZ = z;
    BossIntroTimer() = kBossIntroTime;
}

void Camera::Init()
{
    m_Layer = 0;
    m_Position = { 0.0f, 10.2f, -6.4f };
    m_Target = { 0.0f, 0.0f, 0.0f };
    m_Trauma = 0.0f;
    m_ShakeTime = 0.0f;
    m_Roll = 0.0f;
    m_Kick = m_KickVelocity = Vector3(0.0f, 0.0f, 0.0f);
    m_Zoom = 1.0f;
    BossIntroTimer() = 0.0f;
}
void Camera::Uninit()
{

}
void  Camera::Update()
{
    Player* player = Manager::GetGameObj<Player>();
    if (!player)
        return;
    
    const float dt = 1.0f / 60.0f;
    Vector3 goal = player->GetPosition();
    goal.y = 0.0f;

    float& intro = BossIntroTimer();
    if (intro > 0.0f)
    {
        // Boss intro: slide over and zoom in (eased), hold, slide back. w = 0 on the player, 1 on her.
        const float elapsed = kBossIntroTime - intro;
        float w = std::min(1.0f, std::min(elapsed, intro) / kIntroSlide);
        w = w * w * (3.0f - 2.0f * w);
        m_Target = goal + (Vector3(m_FocusX, 0.0f, m_FocusZ) - goal) * w;
        m_Zoom = 1.0f - (1.0f - kIntroZoom) * w;
        if (!MenuOpen())
            intro = std::max(0.0f, intro - dt);
    }
    else
    {
        m_Zoom = 1.0f;
        // Smooth follow; snap if the player teleported (new floor)
        Vector3 diff = goal - m_Target;
        if (VectorMag(diff) > 6.0f)
            m_Target = goal;
        else
            m_Target += diff * std::min(1.0f, 8.0f * dt);
    }

    // Trauma shake: keeps running during hit-stop (this object is never paused), which is
    // what makes a frozen frame still feel like an impact
    m_ShakeTime += dt;
    const float amount = m_Trauma * m_Trauma;
    const float t = m_ShakeTime * kShakeSpeed;
    Vector3 shake(Noise(1.0f, t), Noise(7.0f, t) * 0.5f, Noise(13.0f, t));
    shake *= kMaxShake * amount;
    m_Roll = kMaxRoll * amount * Noise(23.0f, t);
    m_Trauma = std::max(0.0f, m_Trauma - kTraumaDecay * dt);

    // Kick spring (critically damped): x'' = -w^2 x - 2w x'
    m_KickVelocity += (m_Kick * (-kKickOmega * kKickOmega) - m_KickVelocity * (2.0f * kKickOmega)) * dt;
    m_Kick += m_KickVelocity * dt;
    shake += m_Kick;

    // Top-down rig from the 2.5D prototype: about 58 degrees looking down
    // C9: Options camera distance scales the offset (75..135 %)
    m_Position = m_Target + Vector3(0.0f, 10.2f, -6.4f) * (DistanceScale() * m_Zoom) + shake;

}
void  Camera::Draw()
{
    m_projection = XMMatrixPerspectiveFovLH(XMConvertToRadians(40.0f),
        (float)SCREEN_WIDTH / SCREEN_HEIGHT, 0.1f, 100.0f);
    Renderer::SetProjectionMatrix(m_projection);
    PostFX::SetDepthRange(0.1f, 100.0f);    // the toon outline reads the depth buffer with these

    // Look slightly ahead of the player so they sit a bit below screen centre
    Vector3 lookAt = m_Position + Vector3(0.0f, -10.2f, 6.6f) * (DistanceScale() * m_Zoom);

    // Shake roll: turn the up vector around the view direction
    const XMVECTOR eye = XMLoadFloat3((XMFLOAT3*)&m_Position);
    const XMVECTOR at = XMLoadFloat3((XMFLOAT3*)&lookAt);
    XMVECTOR up = XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);
    if (m_Roll != 0.0f)
        up = XMVector3Rotate(up, XMQuaternionRotationAxis(XMVector3Normalize(at - eye), m_Roll));
    m_ViewMatrix = XMMatrixLookAtLH(eye, at, up);

    Renderer::SetViewMatrix(m_ViewMatrix);
    Renderer::SetCameraPosition(m_Position);
}
