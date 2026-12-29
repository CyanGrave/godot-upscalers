#[compute]

#version 450

#VERSION_DEFINES

// Puts the finished 3D picture of one view into the picture of the window without 2D, in the HDR10 format of the window.

layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;

layout(set = 0, binding = 0) uniform sampler2D view_picture;
layout(rgb10_a2, set = 1, binding = 0) uniform restrict writeonly image2D window_picture;

layout(push_constant, std430) uniform Params {
	ivec2 position;
	ivec2 size;
	float paper_white_nits;
	float max_value;
	float black_nits;
	uint source_is_srgb;
}
params;

#include "../hdr10_inc.glsl"

void main() {
	ivec2 pixel = ivec2(gl_GlobalInvocationID.xy);
	if (any(greaterThanEqual(pixel, params.size))) {
		return;
	}
	vec3 color = texelFetch(view_picture, pixel, 0).rgb;
	if (params.source_is_srgb != 0) {
		color = hdr10_srgb_to_linear(color);
	}
	ivec2 to = params.position + pixel;
	imageStore(window_picture, to, vec4(hdr10_encode(color, params.paper_white_nits, params.max_value, params.black_nits, vec2(to) + 0.5), 1.0));
}
