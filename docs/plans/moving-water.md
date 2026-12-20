# Moving water and splashes

Follows [fluid-volumes.md](fluid-volumes.md), whose surface is one flat face that only its shading ripples. Playtesters
found splashes flat and cheap, and the owner wants a surface that moves. Designed with Gemini Neon and approved by the
owner on 2026-12-19, to be built in this order, each stage complete and measured by itself on the Intel iGPU at
1920x1080 (the method is in [evidence/fluid-volumes](evidence/fluid-volumes/README.md)).

## 1. A splash made of water

Content only. `scripts/gen_splash_textures.py` draws four textures of four variations each: a droplet, a torn sheet,
spray and a ring of foam. `effects/splash.sdata` uses the facings particles already have, so that only a little mist
faces the camera: foam rings lie `flat` on the water, a core stands `upright`, and a crown of sheets and thin droplets
go along their `velocity`.

## 2. Particles in the scene's light, with soft edges

- `lit`, off by default, on a billboard emitter: each corner takes the ambient light and the view's lights, without
  their shadows, by a normal rounded over the quad. Per vertex, as per pixel costs overdraw times lights.
- `soft`, metres, 0 by default: a quad fades within this of the opaque scene behind it. Only a frame that draws one
  reads the depth (`IRenderFeature::ReadsOfScene`). The water's own surface writes no depth, so it fades nothing there.
- The instance record stays 32 bytes. Limit: 0.10 ms for a splash near the eye, nothing when no such particle is drawn.

## 3. A surface that rises and falls

- **The grid.** `fluid_volume` gains `surface_cell`, metres, 0.25 by default and 0 for one flat face. The cook cuts the
  face along world-aligned lines, so volumes set side by side meet vertex to vertex. Past 65536 vertices it takes larger
  cells and warns.
- **Height.** The ripple map holds the rings' height beside their lean. A vertex shader of the fluid's own moves the
  grid by that and by an ambient swell, which the material gives a height and a length. Up and down only: a sideways
  move would pull the surface off its walls.
- **The flat plane stays the truth.** Swimming, floating and what counts as under never read the waves: a server draws
  none and each machine's differ. Which side of the surface is seen is the eye's side of the plane, not which way a
  triangle faces.
- **The eye.** It is kept to one side of the plane by centimetres, so the surface settles to the plane close around an
  eye that is near it.
- **Limits.** 0.25 m either way, with the cooked bounds grown to match. Added cost under 0.15 ms, and the surface's
  fragment shader still 16 pixels wide.

## 4. Waves that meet things

- A height field around the eye, 512 x 512 over 32 m, stepped 60 times a second by the wave equation on the GPU and drawn
  between steps, takes the place of the analytic rings behind the same map. Waves turn back at the edge of the water,
  cross, go round corners and trail what swims.
- What is water is drawn into a mask from the surfaces in view. The map's own edge damps them.
- It costs nothing with no water in view, and stops once the water has been still for five seconds.
- Limits: median 0.15 ms and 0.25 ms at the 99th percentile, at most 4 steps a frame.

## Left out

- Gameplay that feels the waves.
- A grid that follows the camera, for open sea: trigger, a surface over 250 m across.
- Hardware tessellation: not in the device floor, and poor on the baseline.
- Splashes tinted by their fluid: a second coloured fluid names its own splash cue.
