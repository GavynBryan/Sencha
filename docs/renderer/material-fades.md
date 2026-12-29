# Material fades

`MaterialFade` (`render/MaterialFade.h`) takes a mesh from one list of materials to another over some seconds, where
giving it the other [material set](resources.md) changes it in one frame. It suits something that has several looks of
its own: lamps that turn from blue to red, armour that heats up. A flash or a stain over whatever a mesh is drawn with
is a [tint](mesh-tints.md), and a substitution several writers may ask for is an [override](mesh-overrides.md).

It holds a material of its own for each part, and a set of them. Whoever owns the entity gives it `Set()` once, calls
`To` with the materials to go to, and `Advance` with the seconds of each frame before extraction. The set never
changes, so neither does the entity.

- `To` starts from what is shown now, so a fade cut short by another does not jump. With 0 seconds it is there at once.
- `MaterialBetween` says what lies between two materials: colours, factors, and shader parameters where both name one
  shader. The rest cannot be between. Textures, shader, pass and shadows are the target's from the start.
- Where a fade is over it still copies its target, so a material edited while the game runs shows.
- The target's pass and shader must be resident, as they are while something holds the target; the fade does.

It is one copy of a material a part a frame, on the thread that owns the caches. Two entities with a fade each do not
draw together, since their materials are their own.
