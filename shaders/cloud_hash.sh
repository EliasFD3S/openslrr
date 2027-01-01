// Hash without sine (Dave Hoskins): a few multiply-adds instead of sin(),
// which the cloud raymarch calls thousands of times per pixel (#612 perf).
float cloudHash(vec3 p)
{
	p = fract(p * 0.1031);
	p += dot(p, p.zyx + 31.32);
	return fract((p.x + p.y) * p.z);
}
