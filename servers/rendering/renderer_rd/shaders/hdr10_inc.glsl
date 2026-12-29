// Used for the window and for the picture without 2D that frame generation gets. Both have to be exactly the same.

vec3 hdr10_srgb_to_linear(vec3 color) {
	return mix(pow((color + vec3(0.055)) * (1.0 / 1.055), vec3(2.4)), color * (1.0 / 12.92), lessThan(color, vec3(0.04045)));
}

// Linear Rec. 709, 1.0 is paper white. Negative values are colors outside of Rec. 709, which Rec. 2020 has. Returns HDR10: Rec. 2020 with the PQ curve (SMPTE ST 2084).
// The darkest value becomes black_nits, the brightest one stays where it is.
vec3 hdr10_encode(vec3 color, float paper_white_nits, float max_value, float black_nits, vec2 pixel) {
	const mat3 rec709_to_rec2020 = mat3(
			0.627404, 0.069097, 0.016391,
			0.329283, 0.919540, 0.088013,
			0.043313, 0.011362, 0.895595);
	float peak_nits = max_value * paper_white_nits;
	vec3 nits = clamp(rec709_to_rec2020 * min(color, vec3(max_value)), vec3(0.0), vec3(max_value)) * paper_white_nits;
	nits = black_nits + nits * (1.0 - min(black_nits / peak_nits, 1.0));
	vec3 y = pow(clamp(nits / 10000.0, vec3(0.0), vec3(1.0)), vec3(0.1593017578125));
	vec3 pq = pow((0.8359375 + 18.8515625 * y) / (1.0 + 18.6875 * y), vec3(78.84375));
	// Hides the steps of 10 bits.
	vec3 dither = fract(vec3(dot(vec2(171.0, 231.0), pixel)) / vec3(103.0, 71.0, 97.0));
	return pq + (dither - 0.5) / 1023.0;
}
