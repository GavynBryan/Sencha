# Reflections

A **reflection volume** is a box a designer fits to a room. Its surfaces are to reflect a picture of
that room, taken by the running game. The volume and the schedule of its pictures are in the tree;
nothing takes the pictures or shows them yet.

## The volume

`ReflectionVolumeComponent` has three fields.

| Field | Means |
|---|---|
| `half_extents` | metres from the centre to each side. Reflections line up with the box, so fit it to the walls |
| `capture_offset` | where the picture is taken from, in metres from the centre |
| `priority` | which counts where several overlap: `VolumePrecedence`, as for probe volumes |

The entity's rotation and scale are ignored. Kyusu draws the box that counts, and for a selected volume
a cross where the picture is taken from (`StrokesOfLightingVolumes`).

## When a picture is taken

`ReflectionCaptureSchedule` decides, from the frame's volumes and the eye. It touches no device, and the
same calls give the same answers, whatever order the volumes are listed in.

- **Slots.** Eight volumes hold a cube each, those nearest the eye. One that holds a slot counts as a
  quarter nearer than it is, so two as far away do not trade it. The rest are counted
  (`VolumesWithoutSlot`), and are to look as they would with no volume.
- **One picture at a time**, a few faces a frame, into a working cube that goes into the slot when its
  sixth face is drawn. A slot holds a whole picture or none. All six faces are taken from the place the
  volume had at the first. Until that one is drawn, another volume may still go before it.
- **Whose turn.** Volumes with no picture yet go first, the nearest before the others. Then those out of
  date, the one with the oldest picture first, so one that never settles cannot keep the rest waiting.
- **Drawn or not.** The faces come again next frame unless `ConfirmFacesDrawn` is called, so a frame with
  no room for them loses nothing.
- **Fading in.** A volume's first picture fades in over a quarter of a second. A later one replaces it.
- **Leaving.** A volume that is no longer listed gives up its slot, and the picture under way if it is
  its own.

## Out of date

A picture is out of date once `HashReflectedContent` gives another number than when its first face was
drawn. One that changes while it is being taken is finished and taken again, even if the change is undone
meanwhile, since some of its faces show it. The number covers the box and the capture point, the still lights whose range reaches the box, whether each has
had its shadow yet, the lighting settings a view carries (`RenderLightSet`), and the zones resident within 200 m
(`kReflectionReach`). Which shadow slot a light holds does not count, nor the order anything is listed in.

It does not cover meshes, materials or textures. `InvalidateAll` puts every picture out of date.
