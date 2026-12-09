// skygen.cpp - makes the title screen's two sky pictures (our own art, no outside images).
//   asset/texture/title/sky_night.png  : night gradient, the Milky Way, 3200 stars, the moon
//   asset/texture/title/sky_day.png    : day gradient, thin cirrus streaks, the sun
// Build (any C++14 compiler, from the project folder):
//   g++ -O2 -std=c++14 -I. reference/tools/skygen.cpp TitleSim.cpp -o skygen && ./skygen
// It writes sky_night.ppm and sky_day.ppm; convert to PNG with any image tool.
// TitleStage.cpp uses the same Hash01(k, 1..3, 91) formula to place the twinkling star sprites.
#include "TitleSim.h"
#include <vector>
#include <cmath>
#include <algorithm>
#include <cstdio>
struct XMFLOAT2 { float x, y; XMFLOAT2(float a, float b) : x(a), y(b) {} };
static unsigned Hash(int x, int z, int seed = 0)
{
    unsigned h = (unsigned)x * 374761393u + (unsigned)z * 668265263u + (unsigned)seed * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}
static float Hash01(int x, int z, int seed = 0) { return (Hash(x, z, seed) & 0xffff) / 65535.0f; }
static const float kSunU = 0.52f, kSunV = 0.52f;
static std::vector<XMFLOAT2> m_BrightStars;
static void Save(int day, const std::vector<F3>& img, int S)
{
    FILE* f = fopen(day ? "sky_day.ppm" : "sky_night.ppm", "wb");
    fprintf(f, "P6\n%d %d\n255\n", S, S);
    for (const F3& c : img)
    {
        auto q = [](float x) { return (unsigned char)(std::max(0.0f, std::min(1.0f, x)) * 255.0f + 0.5f); };
        unsigned char p[3] = { q(c.x), q(c.y), q(c.z) };
        fwrite(p, 1, 3, f);
    }
    fclose(f);
}
int main()
{
        const int S = 1024;
        auto noise = [](float x, float y, int seed)
        {
            const int x0 = (int)floorf(x), y0 = (int)floorf(y);
            const float fx = x - x0, fy = y - y0;
            const float sx = fx * fx * (3.0f - 2.0f * fx), sy = fy * fy * (3.0f - 2.0f * fy);
            const float a = Hash01(x0, y0, seed), b = Hash01(x0 + 1, y0, seed), c = Hash01(x0, y0 + 1, seed), d = Hash01(x0 + 1, y0 + 1, seed);
            const float top = a + (b - a) * sx, bottom = c + (d - c) * sx;
            return top + (bottom - top) * sy;
        };
        auto fbm = [&](float x, float y, int octaves, int seed)
        {
            float n = 0.0f, amp = 0.5f, total = 0.0f;
            for (int o = 0; o < octaves; o++)
            {
                n += noise(x, y, seed + o) * amp;
                total += amp;
                x *= 2.03f;
                y *= 2.03f;
                amp *= 0.5f;
            }
            return n / total;
        };
        m_BrightStars.clear();
        for (int day = 0; day < 2; day++)
        {
            std::vector<F3> img(S * S);
            for (int y = 0; y < S; y++)
                for (int x = 0; x < S; x++)
                {
                    const float u = (x + 0.5f) / S, v = (y + 0.5f) / S;
                    F3 c;
                    if (day)
                    {
                        const float h = powf(v, 1.7f);
                        c = Lerp(Lerp(F3(0.13f, 0.32f, 0.75f), F3(0.32f, 0.57f, 0.92f), std::min(1.0f, h * 2.0f)),
                                 F3(0.78f, 0.87f, 0.96f), std::max(0.0f, h * 2.0f - 1.0f));
                        // cirrus: noise stretched sideways into thin streaks, faint, mostly up high
                        const float n = fbm(u * 5.0f, v * 22.0f, 5, 41);
                        const float streak = std::max(0.0f, (n - 0.55f) * 2.6f) * (1.0f - v * 0.6f);
                        c = Lerp(c, F3(0.97f, 0.98f, 1.0f), std::min(0.55f, streak));
                        // the sun: a white disc in a warm glow
                        const float d = sqrtf((u - kSunU) * (u - kSunU) + (v - kSunV) * (v - kSunV));
                        c += F3(1.0f, 0.86f, 0.62f) * (0.45f * expf(-d / 0.025f) + 0.22f * expf(-d / 0.11f));
                        if (d < 0.016f)
                            c = Lerp(c, F3(1.0f, 1.0f, 0.95f), std::min(1.0f, (0.016f - d) / 0.003f));
                    }
                    else
                    {
                        c = Lerp(F3(0.008f, 0.012f, 0.045f), F3(0.05f, 0.07f, 0.17f), powf(v, 1.5f));
                        // the Milky Way: a soft band across the sky, cloudy with dark lanes of dust
                        const float along = (u - 0.1f) * 0.6f - (v - 0.15f) * 0.8f;     // distance from the band's line
                        const float band = expf(-(along * along) / (0.11f * 0.11f));
                        const float glow = fbm(u * 9.0f, v * 9.0f, 5, 53);
                        const float dust = fbm(u * 18.0f + 3.0f, v * 18.0f, 4, 61);
                        c += F3(0.20f, 0.20f, 0.30f) * band * glow * std::max(0.2f, 1.0f - std::max(0.0f, dust - 0.55f) * 3.0f);
                    }
                    img[y * S + x] = c;
                }
            if (!day)
            {
                // stars: mostly faint pin-pricks, a few bright ones with a soft glow; white, blue-white
                // or yellowish. The brightest are kept for the twinkle sprites.
                auto add = [&](float cx, float cy, float radius, const F3& col)
                {
                    const int r = (int)ceilf(radius * 3.0f);
                    for (int dy = -r; dy <= r; dy++)
                        for (int dx = -r; dx <= r; dx++)
                        {
                            const int px = (int)cx + dx, py = (int)cy + dy;
                            if (px < 0 || py < 0 || px >= S || py >= S)
                                continue;
                            const float ex = px + 0.5f - cx, ey = py + 0.5f - cy;
                            img[py * S + px] += col * expf(-(ex * ex + ey * ey) / (radius * radius));
                        }
                };
                for (int k = 0; k < 3200; k++)
                {
                    const float sx = Hash01(k, 1, 91) * S, sy = Hash01(k, 2, 91) * S * 0.92f;
                    const float mag = powf(Hash01(k, 3, 91), 7.0f);           // most stars are faint
                    const float tint = Hash01(k, 4, 91);
                    const F3 col = tint < 0.3f ? F3(0.75f, 0.85f, 1.0f) : tint < 0.8f ? F3(1.0f, 1.0f, 1.0f) : F3(1.0f, 0.88f, 0.7f);
                    add(sx, sy, 0.55f + 1.6f * mag, col * (0.35f + 1.4f * mag));
                    if (mag > 0.45f && m_BrightStars.size() < 40)
                        m_BrightStars.push_back(XMFLOAT2(sx / S, sy / S));
                }
                // the moon: a pale disc, darker seas, slightly darker at the rim, and a halo
                const float mx = kSunU * S, my = kSunV * S, mr = 30.0f;
                for (int dy = -110; dy <= 110; dy++)
                    for (int dx = -110; dx <= 110; dx++)
                    {
                        const int px = (int)mx + dx, py = (int)my + dy;
                        const float d = sqrtf((float)(dx * dx + dy * dy));
                        F3& p = img[py * S + px];
                        if (d < mr)
                        {
                            const float sea = fbm((mx + dx) * 0.06f, (my + dy) * 0.06f, 4, 97);
                            const float rim = sqrtf(1.0f - (d / mr) * (d / mr));
                            const float edge = std::min(1.0f, (mr - d) / 1.5f);
                            p = Lerp(p, F3(0.96f, 0.95f, 0.86f) * (sea > 0.55f ? 0.74f : 1.0f) * (0.75f + 0.25f * rim), edge);
                        }
                        else
                            p += F3(0.35f, 0.42f, 0.6f) * (0.35f * expf(-(d - mr) / 10.0f) + 0.12f * expf(-(d - mr) / 45.0f));
                    }
            }

            Save(day, img, S);
        }
    printf("done, %d bright stars\n", (int)m_BrightStars.size());
}
