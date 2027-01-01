# Golden images

The renderer's only pixel-level coverage. Everything else in the suite runs
without a device, which is right for policy and blind to the thing a renderer
exists to produce.

## Why it exists

A whole class of defect leaves every counter correct, every assertion green, and
the validation layers silent, and shows up only in the image:

- a material setting parsed, validated, written, round-tripped, given an editor
  slider, and never reaching a shader (alpha masking, for months);
- two paths that should agree drifting apart (the background skipping the
  display transform the scene went through);
- a pass drawing the right geometry through the wrong state;
- a uniform range silently truncated so a shader reads a block that is not there.

Every one of those was found by a person looking at a capture, which means they
were found at whatever rate someone happened to look.

## What it does

`test/render_golden/GoldenImageTests.cpp` runs the shipped host against a scene,
captures one frame, and compares it byte for byte against a reference committed
under `test/render_golden/references/`.

The comparison is exact because the renderer is bit-deterministic frame to frame
on one build. That is measured, not assumed: three separate runs of the probe
scene produced byte-identical PNGs. Exactness is worth more than a tolerance
here — a threshold that hides a one-percent shading change hides the defects
this is for.

It **skips** without a display rather than failing, so a machine that cannot run
it says so instead of blocking. It cooks its own fixtures on every run -- the
runtime loads only cooked scenes and `.cooked/` is gitignored, so a test that
assumed the cook existed passed only on machines with local leftovers, which is
exactly how the first version of this harness shipped. The cook being inside
the net is also correct on its own terms: a cook change that moves the image
should fail here.

Scenes that place assets by handle (the skinned rig) cook through the editor
instead -- `kyusu +editor.open <level> +cook --rebuild full` -- because a handle cannot
reproduce its path without its store, and the editor is the process composed
with all of them. The assetless cook is for brush-only levels.

## When it fails

One of two things is true, and only a person can say which.

**Something broke.** Open the `.actual.png` written beside the reference and
compare. The failure message carries the differing-pixel count, which is a
decent first signal: a few pixels along an edge is not the same finding as four
percent of the frame.

**The change was meant to alter the image.** Then the reference is stale.
Replace it with the capture **in the same commit as the change that moved it**,
so the diff shows the picture changing next to the reason it changed. That
review — is this new image right? — is the ongoing cost of this mechanism, and
it is the whole point: it puts a person in front of the pixels exactly when the
pixels move, rather than months later.

The failure message reports how many channels moved by how many 8-bit levels, the
largest move, and the mean signed difference per channel. That report is for the
person reviewing the image and never changes the verdict: a one-level rounding shift
across a re-baseline reads very differently from a real change.

Never widen a tolerance to make a failure go away. There is no tolerance.

## The tonemap ramp

`TonemapRamp` is the one comparison with no reference image. It renders an unlit
surface at several emissive values through the shipped host and checks the centre
pixel against the display transform worked out on the CPU, within one level. An image
reference can only say the picture has not moved; this says the transform is applied
exactly once, whatever the references were recorded from.

## The shadow twins

`ShadowTwin` compares pictures with each other, not with references. A render host figure is
drawn at `render_host.origin` and again kilometres from there, with `render_host.camera.pose`
measured from the same origin. The two pictures cannot be equal: far out, every position rounds
to a different float. Each is therefore also drawn with `render.shadow.darkness 0`, and what the
shadows darken, the unshadowed picture less the shadowed one, is compared between the twins. It
is compared only where the unshadowed twins agree within 8 levels: where a mesh's or a light's
edge moves a pixel, the darkening moves with it, and that is not a shadow moving.

The comparison proves nothing if there is nothing to compare, so the twin at the origin must
darken at least 0.1% of its pixels, and each far twin must leave at least 90% of its pixels
under still light. `ShadowTwinMeasure` holds all four cases on pictures made in the test.

What is counted is channels whose darkening moved by more than 8 levels, per pixel of the frame
(1280x720). A shadow edge a texel off moves every pixel along the edge, and acne moves the whole
lit floor. The mutation is every shadow lookup shifted 5 micrometres for each metre from the
origin: 6 mm at 2 km, a third to a half of a texel where these figures' shadows fall, and 3 cm at
10 km.

| Figure | | 2 km | 10 km | 50 km |
|---|---|---|---|---|
| `shadow_spot` | measured | 0 | 0.0005% | 0.008% |
| | allowed | 0.01% | 0.01% | 0.05% |
| | mutated | 0.012% | 0.20% | 0.69% |
| `shadow_point` | measured | 0.0009% | 0.025% | 0.062% |
| | allowed | 0.05% | 0.05% | 0.15% |
| | mutated | 0.078% | 0.33% | 0.68% |
| `shadow_light_image` | measured | 0 | 0.35% | 0.071% |
| | allowed | 0.7% | 0.7% | 0.7% |
| | mutated | 0.36% | 2.2% | 5.9% |

The carried light's strip meets the floor at a grazing angle, where a small shift moves the stairs
of a long shadow edge, so it is allowed more and its twin misses the mutation at 2 km. A 5 µm/m
shift gives it 2.2% at 10 km and 5.9% at 50 km. The run prints the shadowed, unshadowed and
darkening comparisons at each distance. Why the twins exist:
[shadows.md](shadows.md#far-from-the-origin).

## When the picture is taken

`StillShotSystem` (`test/fixtures/render_host/StillShot.cpp`) counts frames from when the level is
resident and everything the host adds to it (links, decals, marks, particles, the UI's picture) has
arrived. It takes the picture at frame 150 of that count and ends the run at frame 300. The particle
figure is emitted at frame 30 of the same count, so the two are always as many frames apart; a frame's
length still varies, so its particles must hold still. A slow disk therefore delays the picture and does
not change it. `render_host.camera.scripted` is the exception: its orbit counts from the start of the
process, for benches, so its view of the scene moves with the delay.

No level named, a level that does not exist or a scene that fails to load ends the run without a
picture. Anything else that never arrives, such as a missing particle effect or a world's zone that
fails to load, leaves the run waiting: the test stops it after 120 seconds, and a run by hand can be
bounded with `app.exit_after_frames`. In a partitioned world only the zone in focus is waited for.

The pictures of Kyusu (`CheckEditorCapture`) are taken at a frame counted from the start of the process.

## Capturing a frame by hand

In the render host, which waits for the scene and then exits:

```sh
SENCHA_PRESENT_MODE=IMMEDIATE build/app/app --game build/test/fixtures/render_host/game.so \
  --content-root test/fixtures/content/assets \
  +map levels/shadow_probe.level \
  +set render_host.still /tmp/frame.png
```

In any other host, from the console:

```
render.screenshot <path.png> [frame]
```

With a frame number it waits until the renderer has drawn that many since the process started. It does
not wait for the level, so an unattended capture should name a frame well after the level arrives.

Capture is unavailable when the surface does not offer `TRANSFER_SRC` usage on
its swapchain images; the command says so rather than failing quietly.

## Adding a scene

Add an entry to `GoldenImageTests.cpp`, run it once, look at the `.actual.png`
it reports, and commit it as the reference if it is right. **Look at it** — a
reference adopted without being read pins whatever was broken at the time.

The scene set is deliberately small. Each one costs about a second of test time
and a hundred kilobytes in the tree, and the coverage that matters is breadth of
*renderer features* in frame, not breadth of content. The first scene is framed
by the level's own spawn point and leaves much of the frame as background: it
covers the sky gradient, the forward pass, textured materials, light falloff,
and the display transform, and a better-framed view of the same scene would
cover more per pixel. That is the obvious next improvement.
