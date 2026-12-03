// characterDitherPS (P5): characterPS with half the pixels thrown away in a checker pattern.
// Player::DrawSilhouette uses it for the parts of the player hidden by walls: you see the real,
// lit character through pixel holes in the wall. See DITHER_SILHOUETTE in pointLitPS.hlsl.
#define CHARACTER_SHADING
#define DITHER_SILHOUETTE
#include "pointLitPS.hlsl"
