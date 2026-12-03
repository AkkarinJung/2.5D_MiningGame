// character.hlsl (P5): constants for the player model's extra passes, set by Player::Draw.
// Used by characterPS (rim light), skinnedOutlineVS / flatColorPS (outline) and the
// silhouette shown where walls hide the player.
cbuffer CharacterBuffer : register(b9)
{
    float4 RimColor;        // rgb = rim colour x strength, w = power (higher = thinner rim)
    float4 CharLight;       // rgb = minimum light on the model
    float4 FlatColor;       // outline / silhouette colour (rgb) and opacity (a)
    float4 OutlineParams;   // x = outline width in world units
}
