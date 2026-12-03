// skinnedOutlineVS (P5): skinnedLitVS with every vertex pushed out along its normal by
// OutlineParams.x. Drawn with front faces culled, only the pushed-out back shell shows
// around the edges of the model: an outline that is the same width from any side.
#define SKINNED_OUTLINE
#include "skinnedLitVS.hlsl"
