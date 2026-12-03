#pragma once
class Scene
{
public:
	virtual ~Scene() {}	// scenes are deleted through Scene* (Manager, Loading)
	virtual void Init() {};
	virtual void Uninit() {};
	virtual void Update() {};
	virtual void Draw() {};
};
