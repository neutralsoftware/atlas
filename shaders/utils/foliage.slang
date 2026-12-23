float3 leafTransmittance(float3 albedo) {
    float3 base = saturate(albedo);
    float3 pigment = pow(max(base, 1e-4), 0.55) * float3(.52, .74, .18);
    return min(pigment, 1.0 - .45 * base);
}

float3 leafBacklight(float3 albedo, float3 normal, float3 view, float3 light) {
    float wrapped = saturate((.28 - dot(normal, light)) / 1.28);
    float alignment = saturate(dot(-view, light));
    float broad = alignment * alignment;
    float tight = broad * broad;
    tight *= tight;
    float rim = pow(1.0 - saturate(abs(dot(normal, view))), 2.5);
    float forward = .9 + 2.8 * tight + .95 * broad;
    return leafTransmittance(albedo) * ((.28 + wrapped) * forward + .34 * rim) / 3.14159265359;
}
