#pragma once
#include "Vector3.h"
#include "component.h"

class GameObject
{
protected:
	bool m_Destroy = false;
	int m_Layer{ 1 };
	float m_CameraZ;

	Vector3 m_Position{ 0.0f, 0.0f, 0.0f };
	Vector3 m_Rotation{ 0.0f, 0.0f, 0.0f };
	Vector3 m_Scale{ 1.0f, 1.0f, 1.0f };

	// Smooth drawing between game updates (Manager::Draw)
	Vector3 m_PrevPosition{ 0.0f, 0.0f, 0.0f };
	Vector3 m_PrevRotation{ 0.0f, 0.0f, 0.0f };
	Vector3 m_SavedPosition{ 0.0f, 0.0f, 0.0f };
	Vector3 m_SavedRotation{ 0.0f, 0.0f, 0.0f };
	bool    m_HasPrev = false;
	bool    m_Interpolating = false;

	std::list<Component*> m_Components;
	GameObject* m_Parent = nullptr;
public:
	virtual ~GameObject() {}	// objects are deleted through GameObject* (Manager, Destory)

	int GetLayer() const { return m_Layer; }

	float GetCameraZ() const { return m_CameraZ; }
	void CalcCameraZ(Vector3 CamPos, Vector3 CamForward)
	{
		Vector3 dir = m_Position - CamPos;
		m_CameraZ = Vector3::dot(dir, CamForward);
	}

	void SetPosition(const Vector3& Position) { m_Position = Position; }

	// ---- Smooth drawing between updates. The game updates 60 times a second; frames drawn in
	// between show each object part of the way from its previous position to its current one.
	void SavePrevious()         // Manager::Update, before the object updates
	{
		m_PrevPosition = m_Position;
		m_PrevRotation = m_Rotation;
		m_HasPrev = true;
	}
	void SnapInterpolation() { m_HasPrev = false; }    // after a teleport, if it is under 2 units
	void BeginInterpolate(float Alpha)                // Manager::Draw, before drawing
	{
		if (!m_HasPrev)
			return;                                     // new this update: draw where it is
		const Vector3 move = m_Position - m_PrevPosition;
		if (move.x * move.x + move.y * move.y + move.z * move.z > 4.0f)
			return;                                     // over 2 units in one update: a teleport
		m_SavedPosition = m_Position;
		m_SavedRotation = m_Rotation;
		m_Interpolating = true;
		m_Position = m_PrevPosition + move * Alpha;
		m_Rotation = Vector3(LerpAngle(m_PrevRotation.x, m_SavedRotation.x, Alpha),
			LerpAngle(m_PrevRotation.y, m_SavedRotation.y, Alpha),
			LerpAngle(m_PrevRotation.z, m_SavedRotation.z, Alpha));
	}
	void EndInterpolate()       // Manager::Draw, after drawing: back to the real position
	{
		if (!m_Interpolating)
			return;
		m_Position = m_SavedPosition;
		m_Rotation = m_SavedRotation;
		m_Interpolating = false;
	}
	static float LerpAngle(float from, float to, float t)    // the short way round
	{
		float d = to - from;
		while (d > XM_PI) d -= XM_2PI;
		while (d < -XM_PI) d += XM_2PI;
		return from + d * t;
	}

	const Vector3& GetPosition() const { return m_Position; }

	void SetRotation(const Vector3& Rotation) { m_Rotation = Rotation; }
	const Vector3& GetRotation() const { return m_Rotation; }

	void SetScale(const Vector3& Scale) { m_Scale = Scale; }
	const Vector3& GetScale() const { return m_Scale; }

	void SetParent(GameObject* Parent) { m_Parent = Parent; }

	XMMATRIX GetMatrx()
	{
		XMMATRIX world, scale, rot, trans;
		scale = XMMatrixScaling(m_Scale.x, m_Scale.y, m_Scale.z);
		rot = XMMatrixRotationRollPitchYaw(m_Rotation.x, m_Rotation.y, m_Rotation.z);
		trans = XMMatrixTranslation(m_Position.x, m_Position.y, m_Position.z);
		world = scale * rot * trans;

		if (m_Parent)
		{
			world *= m_Parent->GetMatrx();
		}

		return world;
	}

	void SetDestory() { m_Destroy = true; }
	bool Destory() 
	{
		if (m_Destroy)
		{
			Uninit();
			delete this;
			return true;
		}
		else
		{
			return false;
		}
	}
	

	virtual void Init() {};
	virtual void Uninit() 
	{
		for (Component* component : m_Components)
		{
			component->Uninit();
			delete component;
		}
	};
	virtual void Update() 
	{
		for (Component* component : m_Components)
		{
			component->Update();
		}
	};

	// Shadow pass (M8): draw depth only, as seen from the moon. Most objects cast no shadow.
	virtual void DrawShadow() {}

	virtual void Draw() 
	{
		// マトリクス設定
		XMMATRIX world = GetMatrx();
		Renderer::SetWorldMatrix(world);

		for (Component* component : m_Components)
		{
			component->Draw();
		}
	};

	template<typename T>
	T* AddGameComponent(GameObject* Object)
	{
		T* component = new T(Object);
		component->Init();
		m_Components.push_back(component);

		return component;
	}

	virtual Vector3 GetFoward()
	{
		XMMATRIX rot = XMMatrixRotationRollPitchYaw(m_Rotation.x, m_Rotation.y, m_Rotation.z);

		Vector3 forward;
		XMStoreFloat3((XMFLOAT3*)&forward, rot.r[2]);
		return forward;
	}

	virtual Vector3 GetRight()
	{
		XMMATRIX rot = XMMatrixRotationRollPitchYaw(
			m_Rotation.x,
			m_Rotation.y,
			m_Rotation.z);

		Vector3 right;
		XMStoreFloat3((XMFLOAT3*)&right, rot.r[0]);
		return right;
	}

};