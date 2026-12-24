# Depth

The renderer has one depth convention, for the game, the editor, linked views and shadow maps:
a view's near plane is at depth 1, its far plane at depth 0, and the nearer of two fragments has
the larger depth. This is usually called reversed Z.

| Owner | Holds |
|---|---|
| `math/ClipDepth.h` | The two depths, and what nearer and between the planes mean |
| `graphics/vulkan/DepthState.h` | The same as Vulkan state: the comparison, the clear value, the border, the sign of a bias, the viewport |
| `engine/shaders/clip_depth.glsli` | The same for shaders; `ClipDepth.TheShadersSpellTheSamePlanes` holds the two together |
| `render/CameraProjection.h` | The projections that give points these depths |

A pass, a shader or a test takes what it needs from these by name and never writes the comparison
or the numbers itself. Depth biases keep the sign a reader expects: `GraphicsPipelineDesc` takes
positive as away from the eye (`DepthBiasConstantAwayFromEye`, `DepthBiasSlopeAwayFromEye`), and
`RasterDepthBiasOf` turns that into Vulkan's sign.

## Why

A perspective projection gives most of its depths to what is near: depth changes with one over the
distance. A 32-bit float gives most of its values to what is near 0. With the far plane at 0 the
two cancel, and one step of depth covers a length that grows with the distance to the surface. With
the near plane at 0 they add up, and it grows with the distance squared.

## Resolution

One step of a 32-bit depth, in millimetres, as computed from the projection matrix
(`DepthResolution.OneDepthStepInMetres`):

| Planes | Distance | Far plane at 1 | Far plane at 0 |
|---|---|---|---|
| Game, 0.1 to 1000 m | 3 m | 0.0054 | 0.0003 |
| | 100 m | 6.0 | 0.0058 |
| | 960 m | 550 | 0.0042 |
| Kyusu, 0.01 to 10000 m | 3 m | 0.054 | 0.0002 |
| | 100 m | 60 | 0.0073 |
| | 1 km | 5960 | 0.091 |
| | 5 km | 149000 | 0.28 |

The depth buffer does not limit what a distant surface resolves. What does is the 32-bit arithmetic of
the vertex shader, a few parts in 2^24 of the distance, and the rounding of the positions
themselves ([shaders.md](shaders.md#projecting-from-the-eye)). Surfaces a millimetre apart at 100 m
and a centimetre apart at a kilometre keep their order with either pair of planes
(`DepthResolution`).

**Orthographic views.** Their depth is linear, so one step is worst at the near plane: about 2^-24
of the distance between the planes, 0.06 mm for the game's and 0.6 mm for Kyusu's. With the near
plane at 0 the steps would be finest there and worst at the far plane.

**Fixed-point formats.** A 24-bit or 16-bit depth has the same step everywhere, so turning the range
round mirrors it and changes nothing: where a device has no 32-bit float depth, distant surfaces
resolve as they would with the near plane at 0.
[Shadow maps](shadows.md) are 16-bit, and follow the convention so that there is one, not for
precision.

## Winning a tie

Two things drawn in one plane do not land on one depth. Where one of them is not wanted, do not draw
it: [a link's opening](linked-views.md#the-wall-an-opening-lies-on) is cut out of the wall it lies
on, and its surface takes no margin. What should show over the other needs a margin, which also
hides whatever stands within it:

- The editor's lines and fills, and decals (`OverlayDepthBias`), take the rasterizer's bias: four steps
  of the depth, and a share of the depth's change across one pixel, which is what a surface seen at a
  grazing angle needs. Lines and fills take the whole of that change. Measured off the wall it is
  about a pixel's width at that distance, so a decal that took it showed through trim a centimetre
  proud from about 10 m. A decal is cut from its surface's own triangles and has only rounding to
  cover: it takes a quarter, which is a centimetre at about 25 m at 1280x720 and 37 m at 1920x1080,
  and still holds on a tilted wall 2 km from the origin.
- [Shadow casters](shadows.md) take the rasterizer's bias away from the light.

## What the tests cover

The projections, the frustum planes, the Vulkan state, the sign of a bias and the resolution
figures above are covered by headless tests. The signs in the shaders, the comparison sampler of
the shadow maps and the outline mask's depth reduction are covered by the golden images only.
