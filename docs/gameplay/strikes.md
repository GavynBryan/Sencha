# Strikes

A strike is one thing hitting another on the simulation authority: a projectile
meeting what it flies into, a contact line touching a character. Whatever made
it, a strike does the same two things, in one place (`StrikeDelivery`,
`strike/StrikeDelivery.h`):

1. It applies its effects to the target, if the target has attributes, with the
   instigator as who applied them and the strike's point and direction as where
   they came from, so a hit reaction pushes the right way.
2. It announces `projectile.hit` at the target, for the target's responses and
   whoever else listens (`docs/gameplay/responses.md`), whether or not it has
   attributes.

Nothing happens to a target that is gone, or that is the instigator. The cue a
strike makes belongs to what made it, and goes to the instigator's cue log with
`AppendSourcedCue`, so a guess and the authority name it the same way.

## Where it struck

`StrikeDelivery::Region` names the part struck, as
`HitRegionResolver::RegionStruck` answers it (`docs/gameplay/projectiles.md`,
"Hit regions"): the part the hit names itself, as a character's anatomy does,
else the target's `HitRegion` the strike's path goes into.

`StrikeDelivery::Scale` asks a hit scale query `{target, region, kind}` what a
strike there counts for. An answer that is not a finite number of at least zero
applies the effects as authored, as does no query.

## Areas

`FindStruckInArea` (`strike/StrikeArea.h`) finds what an area reaches: whatever
overlaps a sphere, as a shot query sees it, that has a pose and is alive, and,
unless sight is not needed, that a ray from just off the centre's surface meets
first. The instigator is left out unless asked for. A projectile's splash
(`docs/gameplay/projectiles.md`) and `strike.area` both use it.

## Verbs

Both are made on the simulation authority alone. Neither checks whether the
actor may strike: a weapon in hand, being alive or a mode is what the ability
requires before it runs them.

`strike.trace` strikes the first thing a ray meets. The ray starts at the
instigator's aim (`AimOf`), goes along it or along `direction` where one is given
(a beam that trails the aim asks `aim.turned_toward` for one), and is scattered within `spread` degrees by a seed
drawn the way a projectile's is (`NextShotSeed`, `strike/ShotSeeds.h`): from
who fired, on which tick, and which of their shots that tick it is. It passes
through a world link for one hop, as `physics.trace` does, and one aimed from
past an opening the instigator is not through starts on that side
(`docs/zone/links.md`, "Which side a shot starts on"). What it meets is
struck with `effect`, scaled by `hit_scale_query` if one is named, and told
`projectile.hit` with `kind`. The cue `impact_cue` is appended where it meets
something, facing out of the surface, and `cue` at the end of what is seen of
the ray from the instigator's side, facing the way it went: where it ends, at
range if it met nothing, or the aperture of the link it passed through. One
aimed from past an opening has left their side already, so `cue` is

- where it is aimed from, when it goes through no other opening;
- as far along the aim as the other opening is, when it goes through one, or
  comes back out by the last of several it was aimed past;
- where it ends, when it comes back out to the instigator's side.

A tracer is drawn from the muzzle to that point, so it never runs on through the
wall behind the aperture; what was struck on the far side is at `impact_cue`.
What `cue` shows falls the instigator's way, and what `impact_cue` shows the way
something they let go of there would, past every opening between.

`strike.area` applies `effect` at `scale` to everything an area of `radius`
reaches around `point`, from the centre, so a hit reaction pushes outward. It
tells nothing `projectile.hit`: it is a splash, not a strike of each. Only what
its effect can change, alive with an `AttributeSet`, is counted towards the 64
it reaches at most, so props never use the places up; past 64 the rest are not
reached, and counted in `BeyondMost`. `cue` is appended at the point whether
or not anything is reached. A landing that strikes the ground around it binds
the landing event in the actor's responses to `strike.area`.
