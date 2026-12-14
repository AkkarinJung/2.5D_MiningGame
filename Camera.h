#pragma once
#include "GameObject.h"
class Camera :public GameObject
{
private:
	//Vector3 m_Position{ 0.0f,0.0f,0.0f };
	Vector3 m_Target{ 0.0f,0.0f,0.0f };
	XMMATRIX m_ViewMatrix;
	XMMATRIX m_projection;
	// Trauma shake (Juicing Your Cameras With Math, GDC 2016): events add trauma (0..1), it
	// falls off linearly, and the camera moves by trauma^2 x smooth noise on three axes plus
	// a little roll. Squaring keeps small hits subtle and makes big ones big.
	float m_Trauma = 0.0f;
	float m_ShakeTime = 0.0f;
	float m_Roll = 0.0f;            // radians, applied to the up vector in Draw
	// Kick: one push along a direction (the attack), springing back. Not noise.
	Vector3 m_Kick{ 0.0f, 0.0f, 0.0f };
	Vector3 m_KickVelocity{ 0.0f, 0.0f, 0.0f };
	// Boss intro: where the camera looks while BossIntroTimer runs, and the zoom it is at now
	float m_FocusX = 0.0f, m_FocusZ = 0.0f;
	float m_Zoom = 1.0f;            // multiplies the camera distance (1 = normal)

public:
	void Init() override;
	void Uninit() override;
	void Update() override;
	void Draw()override;

	XMMATRIX GetViewMatrix() { return m_ViewMatrix; }
	// C9 Options: camera distance (1 = 100%), multiplies the height and back offset
	static float& DistanceScale() { static float scale = 1.0f; return scale; }
	XMMATRIX GetProjectionMatrix() { return m_projection; }   // for damage numbers (screen position)

	Vector3 GetFoward()override
	{
		Vector3 forward = m_Target - m_Position;
		forward.normalize();

		return forward;
	}
	Vector3 GetRight()override
	{
		Vector3 forward = m_Target - m_Position;
		Vector3 up = Vector3(0.0f, 1.0f, 0.0f);
		Vector3 right = Vector3::cross(up, forward);
		right.normalize();

		return right;

	}

	// Shake by about amount tiles at its peak (old Shake values keep their size). Several
	// shakes add up as amplitudes: trauma^2 grows by amount / kMaxShake.
	void AddShake(float amount);
	// Push the camera amount tiles along (dirX, dirZ); it springs back in about 0.15 s.
	void Kick(float dirX, float dirZ, float amount);
	// Boss intro: slide over to (x, z) and zoom in, hold, then come back to the player, over
	// kBossIntroTime seconds (GameState.h); the game is frozen meanwhile.
	void FocusBoss(float x, float z);
	// The ground point the camera looks at (the player, or during the boss intro the point
	// sliding over to the boss): Player puts the lamp and the sight there during the intro
	Vector3 GetLookPoint() const { return m_Target; }

};

