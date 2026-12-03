#pragma once
// Small helpers that several modules used to copy into their own .cpp files.
// Header-only (inline), so any .cpp can include it without adding to the build.

#include <cstdint>
#include <algorithm>

// Release a COM object (D3D buffer, shader, texture...) if there is one, and forget it.
// Calling it twice, or on a pointer that was never created, is safe.
template<typename T>
inline void SafeRelease(T*& p)
{
    if (p)
    {
        p->Release();
        p = nullptr;
    }
}

// Colours in the data tables are 0xRRGGBB. These turn them into 0..1 floats and back.
inline void Rgb(uint32_t rgb, float& r, float& g, float& b)
{
    r = ((rgb >> 16) & 0xFF) / 255.0f;
    g = ((rgb >> 8) & 0xFF) / 255.0f;
    b = (rgb & 0xFF) / 255.0f;
}

// 0..1 each (clamped) -> 0xRRGGBB, rounded to the nearest step
inline uint32_t PackRgb(float r, float g, float b)
{
    auto c = [](float v) { return (uint32_t)(std::min(1.0f, std::max(0.0f, v)) * 255.0f + 0.5f); };
    return (c(r) << 16) | (c(g) << 8) | c(b);
}

// Halfway to white: the bright version of a colour (glows, flashes, ore sparkles)
inline uint32_t Lighten(uint32_t rgb)
{
    float r, g, b;
    Rgb(rgb, r, g, b);
    return PackRgb(r * 0.5f + 0.5f, g * 0.5f + 0.5f, b * 0.5f + 0.5f);
}
