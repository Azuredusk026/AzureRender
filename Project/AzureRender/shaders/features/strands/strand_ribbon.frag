#version 450
layout(early_fragment_tests) in;
layout(location=0) in vec3 color;
layout(location=1) noperspective in vec4 footprint;
layout(location=0) out vec4 weighted;
layout(location=1) out vec4 optical;

void main() {
    // Integrate the projected ribbon across a one-pixel box. Energy vanishes
    // continuously with its physical width, even when geometry is widened for AA.
    float d = abs(footprint.x);
    float r = max(footprint.y, 0.);
    float coverage = clamp(min(2. * r, r + .5 - d), 0., 1.);
    float alpha = min(.985, coverage * footprint.z);
    float w = alpha * footprint.w;
    weighted = vec4(color * w, 0.);
    optical = vec4(w, -log2(1. - alpha), 0., 0.);
}
