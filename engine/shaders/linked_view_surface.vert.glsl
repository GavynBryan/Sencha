#version 450

// The surface a linked view is seen on: a box whose front is the aperture's
// rectangle and whose other faces reach Back behind it, so a near plane that
// cuts the front still meets a face. Thirty-six vertices from gl_VertexIndex,
// one instance per aperture. docs/renderer/linked-views.md, "The surface".

layout(push_constant) uniform SurfacePush
{
    mat4 ViewProjection;
    vec4 InverseExtent;
} Push;

layout(location = 0) in vec3 InOrigin;
layout(location = 1) in uint InTarget;
layout(location = 2) in vec3 InRight;
layout(location = 3) in vec4 InColor;
layout(location = 4) in vec3 InUp;
layout(location = 5) in vec3 InBack;

layout(location = 0) flat out uint OutTarget;
layout(location = 1) flat out vec4 OutColor;

// Corner bits: 1 right, 2 up, 4 back.
const int kCorners[36] = int[36](
    0, 1, 3, 0, 3, 2,
    4, 6, 7, 4, 7, 5,
    0, 2, 6, 0, 6, 4,
    1, 5, 7, 1, 7, 3,
    0, 4, 5, 0, 5, 1,
    2, 3, 7, 2, 7, 6);

// The back corners stand this far inside the rim, metres, so the sides never
// lie on the recess walls they run along.
const float kSideInset = 0.001;

void main()
{
    const int corner = kCorners[gl_VertexIndex];
    const bool back = (corner & 4) != 0;
    const float rightLength = max(length(InRight), 1.0e-6);
    const float upLength = max(length(InUp), 1.0e-6);
    const float rightScale = back ? max(rightLength - kSideInset, 0.0) / rightLength : 1.0;
    const float upScale = back ? max(upLength - kSideInset, 0.0) / upLength : 1.0;
    const float x = (corner & 1) != 0 ? 1.0 : -1.0;
    const float y = (corner & 2) != 0 ? 1.0 : -1.0;
    const vec3 position = InOrigin + InRight * (x * rightScale) + InUp * (y * upScale) + (back ? InBack : vec3(0.0));

    OutTarget = InTarget;
    OutColor = InColor;
    gl_Position = Push.ViewProjection * vec4(position, 1.0);
}
