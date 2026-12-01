#pragma once
// Blend: smooth drawing between game updates for things kept in their own lists instead of
// as game objects (monsters, pickups, projectiles). The game updates 60 times a second and
// frames drawn in between show each one part of the way from where it was at the last
// update to where it is now (see FrameRate.h and GameObject::BeginInterpolate).
//
//   Update:  item.blend.Save(item.x, item.y, item.z);    first thing, every update
//   Draw:    item.blend.At(item.x, item.y, item.z, Manager::GetRenderAlpha(), x, y, z);

struct BlendPos
{
    float prevX = 0.0f, prevY = 0.0f, prevZ = 0.0f;
    bool  saved = false;            // false: new since the last update, draw where it is

    void Save(float x, float y, float z)
    {
        prevX = x;
        prevY = y;
        prevZ = z;
        saved = true;
    }

    void At(float x, float y, float z, float alpha, float& outX, float& outY, float& outZ) const
    {
        const float dx = x - prevX, dy = y - prevY, dz = z - prevZ;
        if (!saved || dx * dx + dy * dy + dz * dz > 4.0f)     // over 2 units: a teleport, snap
        {
            outX = x;
            outY = y;
            outZ = z;
            return;
        }
        outX = prevX + dx * alpha;
        outY = prevY + dy * alpha;
        outZ = prevZ + dz * alpha;
    }
};
