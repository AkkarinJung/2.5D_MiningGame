// flatColorPS (P5): one flat colour (CharacterBuffer.FlatColor), for the player's outline and
// for the silhouette drawn where a wall hides the player.
#include "common.hlsl"
#include "character.hlsl"

float4 main(in PS_IN In) : SV_Target
{
    return FlatColor;
}
