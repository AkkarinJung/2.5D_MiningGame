// cutoutPS: pointLitPS that throws away pixels under half alpha and draws the rest solid.
// TownDecor uses it for the nature models: leaf, grass and flower cards get clean edges with no
// blending, so they need no sorting. See ALPHA_CUTOUT in pointLitPS.hlsl.
#define ALPHA_CUTOUT
#include "pointLitPS.hlsl"
