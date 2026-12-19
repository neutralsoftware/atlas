float3 leafTransmittance(float3 albedo) {
    float3 pigment = sqrt(saturate(albedo)) * float3(.38, .58, .13);
    return min(pigment, 1.0 - .55 * saturate(albedo));
}

float3 leafBacklight(float3 albedo, float3 normal, float3 view, float3 light) {
    float wrapped = saturate((.18 - dot(normal, light)) / 1.18);
    float alignment = saturate(dot(-view, light));
    float lobe = alignment * alignment;
    lobe *= lobe;
    return leafTransmittance(albedo) * ((.24 + wrapped) * (.8 + 2.6 * lobe * lobe) / 3.14159265359);
}
