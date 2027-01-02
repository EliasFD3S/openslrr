// Schlick reflectance at an air/dielectric interface, IOR about 1.5.
float coatFresnel(float cosine)
{
    float t = 1.0 - saturate(cosine);
    float t2 = t * t;
    return 0.04 + 0.96 * t2 * t2 * t;
}
