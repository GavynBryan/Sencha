# Post effects

A game adds a look by registering a shader, not by writing render code. It never
implements `IRenderFeature`, opens a rendering scope, or sees a Vulkan handle.

## Registering an effect

`Game::OnRegisterPostEffects(PostEffectCatalog&)` runs at startup. A `PostEffectDesc` is a
name, SPIR-V, a domain, and an order; a duplicate name or a duplicate (domain, order) is
refused, because effects compose in that order, and the engine logs each refusal with its
reason. The catalog keeps its own copy of the SPIR-V, so a module's data is not read after
registration, and starts each `Engine::Run` holding only the engine's effects. Every effect
compiles when the renderer sets up rather than on the frame it first has weight; one that
fails to compile is skipped, and not tried again.

When a display effect runs, the frame's outlines are drawn after the transform and before
the display effects, so a fade covers them too. See [outlines.md](outlines.md).

Compile the shader with `sencha_compile_shader` and embed it with `sencha_embed_spirv`,
passing `SENCHA_SHADER_INCLUDE_DIR` as an include directory. Both ship in the SDK.

```cmake
sencha_compile_shader(SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/my_effect.frag.glsl" STAGE frag
                      INCLUDE_DIRS "${SENCHA_SHADER_INCLUDE_DIR}" OUTPUT_SPV _spv)
sencha_embed_spirv(SOURCE_SPV "${_spv}" VAR_NAME kMyEffectSpv OUT_HEADER _header)
```

```glsl
#version 450
#include "post_effect.glsli"

void main()
{
    outColor = SampleScene(vUv + post.params[0].xy * post.weight);
}
```

`post_effect.glsli` is the whole interface: the bindless image array and a 120-byte push
block holding the source image, the scene's depth, the texel size, wall seconds that keep
advancing while the simulation is paused, the weight, four `vec4` params, and what turns a
depth into a place. `SceneViewPosition(uv)` is where what is drawn at `uv` stands, measured
from the eye, for an effect that depends on distance. It is for scene and display effects: a
screen effect runs after the depth is gone, and its `depthIndex` reads `0xFFFFFFFF`.
`maskIndex` reads that until something publishes it. An effect that needs a descriptor of its own,
or more than the 128 bytes every device guarantees, is a design conversation rather than a
bigger block.

The engine ships `sencha.fade`, a display-domain fade to `params[0].rgb`,
`sencha.crt`, a [screen effect](#the-crt-effect),
`sencha.submerged` and `sencha.fluid_film`, the scene effects of [looking from inside a fluid](#the-submerged-effect)
and of [going through its surface](#the-fluid-film-effect), and
`sencha.bloom`, a scene effect at `kBloomOrder`, so an effect below that order changes the light
that blooms and one above it changes the bloomed picture: light above `params[0].x` is blurred at quarter
resolution with a spread of `params[0].z` (1 is gapless; more leaves gaps thin lines fall into) and added back at `params[0].y` times the
weight. Bloom is the one effect the engine records itself (`PostEffectKind::Bloom`),
because it takes several passes; the level editor's selection glow draws through the
same `BloomPass`. A game rarely writes bloom itself: the game, a world, a graph or a scene
authors it as [presentation settings](presentation-settings.md), which the engine holds as a
contribution below every game order.

## Domains

| Domain | Sees | Runs |
|---|---|---|
| `Scene` | linear scene-referred light | before the output transform |
| `Display` | linear display-referred light, in [0,1] | after it |
| `Screen` | the finished frame, application UI included | after the application UI, before the development overlay |

With no display effect the output pass applies the transform as usual. With one, the chain
runs the transform into a plane first, so one display effect costs its own pass plus that
transform pass, and the present draw stays. Further effects in either domain cost one pass
each. Nothing active costs nothing: a contribution at weight 0 is not scheduled, the chain
records nothing, and its two planes are released after a quiet interval.

A screen effect is for a look that belongs to the monitor rather than the scene, so the
HUD and menus go through it with everything else. The first one active redirects the
output draw and the UI into a screen source ([frame.md](frame.md#screen-effects)) and
costs its own pass; the frame's last screen effect writes the window, and each one before
it costs a pass through the chain's planes. `SampleScene` reads the frame so far, and
`gl_FragCoord` is in the window's pixels. Pointer input is not remapped, so an effect that
moves the picture moves it away from where a click lands. Kyusu's viewports draw no
screen effects.

## The CRT effect

`sencha.crt` is the screen effect the engine ships: a bulged, round-cornered screen with
scanlines, phosphor stripes, a horizontal smear and a vignette, in one pass over three
samples with no history, so it adds no latency. `CrtEffectParams`
(`render/post/CrtEffect.h`) is its look at weight 1, and `ToParams()` lays it out for a
contribution. The weight scales every strength, so it is the intensity and 0 is the frame
untouched.

It is off by default and the player turns it on. A game that wants the filter calls
`RegisterCrtEffectCVars(engine.Console().Registry(), world, engine.PostEffects())` from its
`OnStart`; nothing registers them otherwise. That gives two saved player settings,
`render.crt.enabled` and `render.crt.intensity`, and a change to either holds the effect on
the World or lets it go. A value saved by an earlier run is queued until the cvar exists and
applied when it is registered. The game offers them by adding rows for those cvars to its
[options page](../gameplay/pause.md); the engine's own page has none. The look's fields are tunables under
`render.crt.` (`curvature`, `corner_radius`, `vignette`, `lines`, `source_lines`,
`scanlines`, `mask`, `mask_pitch`, `blur`, `gain`), not saved. A game that wants the screen
on its own terms holds a contribution to `kCrtEffectName` itself, at a higher `Order`.

`SourceLines` gives the look of a low-resolution signal: the frame is read at that many
rows, each at its centre, and the smear is measured in columns of the same size. Set
`LineCount` to match so each row gets one beam. The frame is still rendered at the
window's size and sampled, so this is not a cheaper frame.

The scanlines are averaged over each pixel in closed form, so a line count the window
cannot resolve fades to its mean instead of beating into moire; `LineCount` 360 is three
pixels a line at 1080p. The stripes are laid on the window's own pixels. Nothing in it
changes over time, so `render.reduced_flashing` has nothing to remove.

## The submerged effect

`sencha.submerged` is the picture seen from inside a fluid, in one pass: what is seen fades into
the fluid's colour with the distance through the fluid, and sways slowly. `SubmergedEffectParams`
(`render/post/SubmergedEffect.h`) is its look, with the clock it sways on, so it stops with a pause. The distance stops at the surface, so a view up
through it shows the world above no hazier than the fluid in between. The fluid's own colour is lost
more slowly than the others, so it carries furthest. The effect runs before bloom, so a light dimmed by the
fluid blooms dimmed. `FluidViewSystem` holds it for a view whose eye is in a
[fluid volume](../physics/fluid-volumes.md#what-it-does-to-a-view).

## The fluid film effect

`sencha.fluid_film` is the last of a fluid running off the view after the eye has gone through its surface: the
picture bent by trickles and tinted with the fluid's colour, clearing from the top down. `FluidFilmEffectParams`
(`render/post/FluidFilmEffect.h`) is its look, and its weight how much is left. `FluidViewSystem` holds it for a
moment at each crossing. `render.reduced_flashing` takes its bend away and leaves the tint.

## Contributions

`SetPostEffect(world, effect, contribution)` holds a contribution in the World's
[store](presentation-contributions.md). One instance of an effect type runs per view, won
by the highest `Order`.

- **Audience.** `AudienceSubject` is one camera subject, matched by `CameraViewIsOwnedBy`
  as camera shakes are. None means every view of this World. A view sees only its own
  World's contributions, so Kyusu's edit viewports see none.
- **Weight.** The owner drives it every frame, on whatever clock suits. The simulation
  clock freezes while paused, so an effect that plays during a pause drives it from
  `FrameUpdateContext::WallDeltaSeconds`.
- **Lifetime.** `Held` ends with its holder entity. `Session` survives pause, level unload,
  and pawn destruction, and ends only by an explicit clear, by `ClearPostEffectsOf(writer)`,
  or when `RemainingWallSeconds` runs out.
