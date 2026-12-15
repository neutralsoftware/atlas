float3 leafTransmittance(float3 albedo) {
    float3 pigment = sqrt(saturate(albedo)) * float3(.19, .27, .12);
    return min(pigment, 1.0 - .82 * saturate(albedo));
}

float3 leafBacklight(float3 albedo, float3 normal, float3 view, float3 light) {
    float wrapped = saturate((.18 - dot(normal, light)) / 1.18);
    float alignment = saturate(dot(-view, light));
    float lobe = alignment * alignment;
    lobe *= lobe;
    return leafTransmittance(albedo) * (wrapped * (.74 + 1.36 * lobe * lobe) / 3.14159265359);
}
