#pragma once

class GameObject;
class Scene;
class Manager
{
private:
	static std::list<GameObject*> m_GameObjects;
	static Scene* m_Scene;
	static Scene* m_NextScene;
	static float m_ChangeTime;
	static float m_RenderAlpha;

public:
	static void Init();
	static void Uninit();
	static void Update();
	// Alpha (0..1): how far the drawn frame is between the last update and the next one.
	// Objects are drawn that far between their last two positions (see GameObject).
	static void Draw(float Alpha = 1.0f);
	static float GetRenderAlpha() { return m_RenderAlpha; }
	// F1 "Profiler": CPU time per object (update, shadow passes, draw) and per frame section
	static void DrawProfilerUI();
	// Sub-rows for that table: an object can time its own parts (shown as their own rows, e.g.
	// "TitleStage / clouds"; they are inside the object's own row, not extra). column 0 update,
	// 1 shadow, 2 draw. ProfilerNow is in ms; nothing is recorded while Measure is off.
	static bool ProfilerOn();
	static double ProfilerNow();
	static void ProfilerAdd(const char* name, int column, double ms);

	template<typename T>
	static void ChangeScene(float time)
	{
		if (m_NextScene != nullptr)
			return;

		m_ChangeTime = time;
		m_NextScene = new T();
	}

	static void ChangeScene(Scene* NextScene)
	{
		if (m_NextScene != nullptr)
		{
			return;
		}
		else
		{
			m_ChangeTime = 0.0f;
			m_NextScene = NextScene;
		}
	}

	template<typename T>
	static T* AddGameObj()
	{
		T* obj = new T();
		obj->Init();
		m_GameObjects.push_back(obj);

		return obj;
	}

	template<typename T>
	static T* GetGameObj()
	{
		for (GameObject* gameObject : m_GameObjects)
		{
			T* find = dynamic_cast<T*>(gameObject);
			if (find != nullptr)
			{
				return find;
			}
		}
		return nullptr;
	}

	template<typename T>
	static std::vector<T*> GetGameObjs()
	{
		std::vector<T*> gameObjects;
		for (GameObject* gameObject : m_GameObjects)
		{
			T* find = dynamic_cast<T*>(gameObject);
			if (find != nullptr)
			{
				gameObjects.push_back(find);
			}
		}
		return gameObjects;
	}


};