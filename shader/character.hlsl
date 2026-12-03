// character.hlsl (P5): constants for the player model's extra passes, set by Player::Draw.
// Used by characterPS (toon bands, rim light), skinnedOutlineVS / flatColorPS (outline),
// characterDitherPS and flatColorPS (the player seen through walls).
cbuffer CharacterBuffer : register(b9)
{
    float4 RimColor;        // rgb = rim colour x strength, w = power (higher = thinner rim)
    float4 CharLight;       // rgb = minimum light on the model
    float4 FlatColor;       // outline / silhouette colour (rgb) and opacity (a)
    float4 OutlineParams;   // x = outline width in world units
    float4 ToonParams;      // x = light bands, y = band edge softness, z = toon strength (0 = smooth)
}
