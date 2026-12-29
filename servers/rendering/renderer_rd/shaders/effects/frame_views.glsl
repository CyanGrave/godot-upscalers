#[compute]

#version 450

#VERSION_DEFINES

// Puts depth and motion of one split screen view at its place in a picture of the whole window.
// Motion is measured in parts of the view and becomes parts of the window.

layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;

layout(set = 0, binding = 0) uniform sampler2D view_depth;
layout(set = 0, binding = 1) uniform sampler2D view_velocity;
layout(r32f, set = 1, binding = 0) uniform restrict writeonly image2D window_depth;
layout(rg16f, set = 1, binding = 1) uniform restrict writeonly image2D window_velocity;

layout(push_constant, std430) uniform Params {
	ivec2 position;
	ivec2 size;
	ivec2 view_size;
	vec2 velocity_scale;
}
params;

void main() {
	ivec2 pixel = ivec2(gl_GlobalInvocationID.xy);
	if (any(greaterThanEqual(pixel, params.size))) {
		return;
	}
	ivec2 from = min(ivec2((vec2(pixel) + 0.5) * vec2(params.view_size) / vec2(params.size)), params.view_size - 1);
	imageStore(window_depth, params.position + pixel, vec4(texelFetch(view_depth, from, 0).r));
	imageStore(window_velocity, params.position + pixel, vec4(texelFetch(view_velocity, from, 0).rg * params.velocity_scale, 0.0, 0.0));
}
