#include "main.h"
#include "manager.h"
#include "renderer.h"
#include "Camera.h"
#include "Player.h"
#include "input.h"
#include <cmath>
#include <algorithm>

namespace
{
    const float kMaxShake = 0.45f;      // tiles of offset at trauma 1
    const float kMaxRoll = 0.035f;      // radians of roll at trauma 1 (about 2 degrees)
    const float kTraumaDecay = 1.4f;    // trauma lost per second (a full shake lasts ~0.7 s)
    const float kShakeSpeed = 13.0f;    // how fast the noise wanders (Hz-ish)
    const float kKickOmega = 25.0f;     // kick spring: critically damped, peaks after 1/omega s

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

void Camera::Init()
{
    m_Layer = 0;
    m_Position = { 0.0f, 10.2f, -6.4f };
    m_Target = { 0.0f, 0.0f, 0.0f };
    m_Trauma = 0.0f;
    m_ShakeTime = 0.0f;
    m_Roll = 0.0f;
    m_Kick = m_KickVelocity = Vector3(0.0f, 0.0f, 0.0f);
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

    // Smooth follow; snap if the player teleported (new floor)
    Vector3 diff = goal - m_Target;
    if (VectorMag(diff) > 6.0f)
        m_Target = goal;
    else
        m_Target += diff * std::min(1.0f, 8.0f * dt);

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
    m_Position = m_Target + Vector3(0.0f, 10.2f, -6.4f) * DistanceScale() + shake;

}
void  Camera::Draw()
{
    m_projection = XMMatrixPerspectiveFovLH(XMConvertToRadians(40.0f),
        (float)SCREEN_WIDTH / SCREEN_HEIGHT, 0.1f, 100.0f);
    Renderer::SetProjectionMatrix(m_projection);

    // Look slightly ahead of the player so they sit a bit below screen centre
    Vector3 lookAt = m_Position + Vector3(0.0f, -10.2f, 6.6f) * DistanceScale();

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

bool Camera::CheckView(Vector3 Position, float Size)
{
    XMMATRIX vp;
    vp = m_ViewMatrix * m_projection;

    XMMATRIX invVp;
    invVp = XMMatrixInverse(nullptr, vp);

    XMFLOAT3 vpos[4];
    vpos[0] = XMFLOAT3(-1.0f, 1.0f, 1.0f);
    vpos[1] = XMFLOAT3(1.0f, 1.0f, 1.0f);
    vpos[2] = XMFLOAT3(-1.0f, -1.0f, 1.0f);
    vpos[3] = XMFLOAT3(1.0f, -1.0f, 1.0f);

    XMVECTOR vposv[4];
    vposv[0] = XMLoadFloat3(&vpos[0]);
    vposv[1] = XMLoadFloat3(&vpos[1]);
    vposv[2] = XMLoadFloat3(&vpos[2]);
    vposv[3] = XMLoadFloat3(&vpos[3]);

    XMVECTOR wposv[4];
    wposv[0] = XMVector3TransformCoord(vposv[0], invVp);
    wposv[1] = XMVector3TransformCoord(vposv[1], invVp);
    wposv[2] = XMVector3TransformCoord(vposv[2], invVp);
    wposv[3] = XMVector3TransformCoord(vposv[3], invVp);

    Vector3 wp[4];
    XMStoreFloat3((XMFLOAT3*)&wp[0], wposv[0]);
    XMStoreFloat3((XMFLOAT3*)&wp[1], wposv[1]);
    XMStoreFloat3((XMFLOAT3*)&wp[2], wposv[2]);
    XMStoreFloat3((XMFLOAT3*)&wp[3], wposv[3]);

    Vector3 v;
    v = Position - m_Position;
    //front
    {
        Vector3 v1, v2;
        v1 = wp[0] - m_Position;
        v2 = wp[2] - m_Position;
        Vector3 n;
        n = Vector3::cross(v1, v2);
        n.normalize();

        float d;
        d = Vector3::dot(n, v);

        if (d < -Size)
            return false;
    }
    //Right
    {
        Vector3 v1, v2;
        v1 = wp[3] - m_Position;
        v2 = wp[1] - m_Position;
        Vector3 n;
        n = Vector3::cross(v1, v2);
        n.normalize();

        float d;
        d = Vector3::dot(n, v);

        if (d < -Size)
            return false;
    }
    //Up
    {
        Vector3 v1, v2;
        v1 = wp[1] - m_Position;
        v2 = wp[0] - m_Position;
        Vector3 n;
        n = Vector3::cross(v1, v2);
        n.normalize();

        float d;
        d = Vector3::dot(n, v);

        if (d < -Size)
            return false;
    }
    //Down
    {
        Vector3 v1, v2;
        v1 = wp[2] - m_Position;
        v2 = wp[3] - m_Position;
        Vector3 n;
        n = Vector3::cross(v1, v2);
        n.normalize();

        float d;
        d = Vector3::dot(n, v);

        if (d < -Size)
            return false;
    }
    return true;
}