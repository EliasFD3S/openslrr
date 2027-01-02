// Single meshes carry the signed screen-door cutoff in the fractional
// part of the material selector. Instanced and array draws use the
// fractional part of their overlay flag. Recover the same 1/256 cut on
// either side of a mesh boundary, including after varying interpolation.
void applyPropLod(float packedCut, vec2 pixel)
{
	float fraction = packedCut - floor(packedCut + 0.5);
	if (abs(fraction) > 0.00048828125) {
		float cut = floor(abs(fraction) * 1024.0 + 0.5) / 256.0;
		float noise = fract(52.9829189 * fract(dot(pixel, vec2(0.06711056, 0.00583715))));
		if (fraction > 0.0 ? noise >= cut : noise < cut)
			discard;
	}
}
