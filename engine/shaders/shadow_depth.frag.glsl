#version 450
#extension GL_GOOGLE_include_directive : require

#include "mesh_clip_fragment.glsli"

void main()
{
    DiscardBehindClipPlane();
}
