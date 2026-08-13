struct VSInput
{
    float3 position : POSITION;
    float2 texcoord : TEXCOORD0;
};

struct PSInput
{
    float4 position : SV_POSITION;
    float2 texcoord : TEXCOORD0;
};

cbuffer SceneConstants : register(b0)
{
    float2 gUvScale;
    float2 gUvOffset;
};

PSInput VSMain(VSInput input)
{
    PSInput output;
    output.position = float4(input.position, 1.0f);
    output.texcoord = input.texcoord * gUvScale + gUvOffset;
    return output;
}

Texture2D<float4> gTexture : register(t0);
SamplerState gSampler : register(s0);

float4 PSMain(PSInput input) : SV_TARGET
{
    return gTexture.Sample(gSampler, input.texcoord);
}
