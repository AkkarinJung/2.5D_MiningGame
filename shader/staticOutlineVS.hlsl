// staticOutlineVS: pointLitVS with every vertex pushed out along its normal by
// OutlineParams.x (shader\character.hlsl), for the held weapon. Drawn with front faces culled
// and flatColorPS, like skinnedOutlineVS on the body: only the pushed-out back shell shows,
// a dark edge the same width as the character's.
#define STATIC_OUTLINE
#include "pointLitVS.hlsl"
