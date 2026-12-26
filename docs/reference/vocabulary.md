# Authored vocabulary: `engine`

Generated from the World's catalog by `RenderVocabularyReference` (`authored/VocabularyReference.h`); change a declaration, not this file.
An argument reads `key: type = default [minimum .. maximum] (units)`; `key?` may be left out and has no default.
A `held vector3` is a place somebody holds: what takes it finds which side of a link's opening it is on, so an ability gives it `aim.origin` and never `aim.start`.

## Verbs

| Verb | Kind | Scope / prediction | Arguments | Result | Refusals | Description |
|---|---|---|---|---|---|---|
| `ability.activate` | instant | gameplay / authority_only | `target: entity`<br>`ability: data asset (ability.definition)`<br>`source?: entity` | — | — | Starts an ability the actor is granted, if admission allows, in the next ability pass; with a source, only the grant that source supplied. |
| `ability.cancel` | instant | gameplay / authority_only | `target: entity`<br>`ability: data asset (ability.definition)` | — | — | Ends the actor's running activations of an ability. |
| `ability.grant` | instant | gameplay / authority_only | `target: entity`<br>`ability: data asset (ability.definition)`<br>`key: string`<br>`source?: entity` | — | — | Lets the actor run an ability, under a key; granting it again under that key changes nothing. |
| `ability.revoke` | instant | gameplay / authority_only | `target: entity`<br>`ability: data asset (ability.definition)`<br>`key: string` | — | — | Takes back an ability granted under a key. |
| `anim.cancel` | instant | gameplay / simulation | `target: entity`<br>`intent: tag` | — | — | Ends the held request this producer asked the entity for. |
| `anim.hold` | lease | gameplay / simulation | `target: entity`<br>`intent: tag` | — | — | Keeps an animated entity presenting an intent until its holder lets go. |
| `anim.present` | instant | cosmetic / presentation | `target: entity`<br>`intent: tag`<br>`lifetime: choice(impulse, fixed) = "impulse"`<br>`ticks: int = 0 [0 .. 4294967295]` | — | — | Plays an intent on the entity's presentation layers, on this machine alone. |
| `anim.request` | instant | gameplay / simulation | `target: entity`<br>`intent: tag`<br>`lifetime: choice(held, fixed, impulse) = "held"`<br>`ticks: int = 0 [0 .. 4294967295]` | — | — | Asks an animated entity to present an intent its rig declares. |
| `application.quit` | instant | gameplay / authority_only | — | — | — | Asks the host to exit. The game's exit handler still sees the request. |
| `audio.loop` | lease | cosmetic / presentation | `sound: data asset (sound.definition)`<br>`target?: entity`<br>`point?: vector3`<br>`gain: float = 1 [0 .. 1]` | — | — | Plays a sound on a loop while held, then its end clip. |
| `audio.mix` | lease | cosmetic / presentation | `state: data asset (mix.state)` | — | — | Puts a mix state in force while held, then fades it out. |
| `audio.music` | lease | cosmetic / presentation | `track: data asset (music.track)`<br>`priority: int = 1 [-2147483648 .. 2147483647]` | — | — | Wants a track while held. The most important that is wanted plays. |
| `audio.play` | instant | cosmetic / presentation | `sound: data asset (sound.definition)`<br>`target?: entity`<br>`point?: vector3`<br>`gain: float = 1 [0 .. 1]` | — | — | Plays a sound once. |
| `camera.fov_scale` | instant | cosmetic / presentation | `scale: float [0.25 .. 4]`<br>`attack: float = 0 [0 ..] (s)`<br>`hold: float = 0 [0 ..] (s)`<br>`release: float = 0 [0 ..] (s)`<br>`subject?: entity` | — | — | Narrows or widens the view for a moment. |
| `camera.fov_scale.hold` | lease | cosmetic / presentation | `scale: float [0.25 .. 4]`<br>`attack: float = 0 [0 ..] (s)`<br>`hold: float = 0 [0 ..] (s)`<br>`release: float = 0 [0 ..] (s)`<br>`subject?: entity` | — | — | Narrows or widens the view while held, then eases back. |
| `camera.shake` | instant | cosmetic / presentation | `profile: data asset (camera.shake)`<br>`scale: float = 1 [0 ..]`<br>`subject?: entity`<br>`point?: vector3`<br>`seed: int = 0` | — | — | Shakes the view once. |
| `camera.shake.hold` | lease | cosmetic / presentation | `profile: data asset (camera.shake)`<br>`scale: float = 1 [0 ..]`<br>`subject?: entity`<br>`point?: vector3`<br>`seed: int = 0` | — | — | Shakes the view while held, then lets it settle. |
| `carry.drop` | instant | gameplay / authority_only | `carrier: entity`<br>`throw_speed: float = 0 [0 ..]` | — | `not_carrying` | Lets go of what the carrier carries. It keeps the motion it had. |
| `carry.take` | instant | gameplay / authority_only | `carrier: entity`<br>`body: entity`<br>`distance: float = 1 [0 ..]`<br>`frequency: float = 5 [0.1 ..]`<br>`damping: float = 1 [0 ..]`<br>`max_force: float = 1500 [0 ..]`<br>`max_torque: float = 200 [0 ..]`<br>`break_distance: float = 1 [0 ..]`<br>`heaviest_mass: float = 100 [0 ..]`<br>`reach: float = 3 [0 ..]` | — | `not_dynamic`<br>`out_of_reach`<br>`already_carried`<br>`already_carrying`<br>`in_chain`<br>`stood_on`<br>`too_heavy` | Takes up a dynamic body and carries it in front of the carrier's aim, on a spring. It still collides with everything but the carrier. |
| `claims.hold` | lease | gameplay / authority_only | `group: tag`<br>`claim: tag`<br>`count: int = 1 [0 .. 4294967295]`<br>`share: float = 0 [0 ..]` | — | — | Holds a place in a group's claim while held: a role, a token, a signal. Refused when every place is taken. |
| `counter.add` | instant | gameplay / authority_only | `name: tag`<br>`amount: int = 1`<br>`holder?: entity` | — | — | Adds to a named number, kept by saves. Reaching zero unsets it. Values past a 32-bit integer are held at its bound. |
| `counter.set` | instant | gameplay / authority_only | `name: tag`<br>`value: int`<br>`holder?: entity` | — | — | Sets a named number, kept by saves. Zero unsets it. Values past a 32-bit integer are held at its bound. |
| `decal.place` | instant | cosmetic / presentation | `mark: data asset (decal.mark)`<br>`point: vector3`<br>`normal: vector3`<br>`target?: entity`<br>`seed: int = 0`<br>`scale: float = 1 [0.01 ..]` | — | `too_many_waiting`<br>`not_a_mark`<br>`not_a_decal_material` | Leaves a mark on a surface, such as a bullet hole. |
| `effect.apply` | instant | gameplay / authority_only | `target: entity`<br>`effect: data asset (effect.definition)`<br>`scale: float = 1`<br>`instigator?: entity`<br>`from?: vector3`<br>`keep?: bool` | — | — | Applies an effect to an entity's attributes. |
| `effect.hold` | lease | gameplay / authority_only | `target: entity`<br>`effect: data asset (effect.definition)`<br>`scale: float = 1`<br>`instigator?: entity`<br>`from?: vector3` | — | — | Keeps a lasting effect on an entity until its holder lets go. |
| `effect.remove` | instant | gameplay / authority_only | `target: entity`<br>`effect?: data asset (effect.definition)`<br>`kinds?: {all?: array of string, any?: array of string, none?: array of string}` | `int` | `nothing_named`<br>`both_named` | Ends an entity's lasting effects of one definition, or of the kinds a tag query matches. |
| `entity.destroy` | instant | gameplay / authority_only | `entity: entity` | — | — | Ends the entity and everything parented under it when this logic pass ends. |
| `entity.gravity.set` | instant | gameplay / authority_only | `target: entity`<br>`up: vector3` | — | — | Turns which way is up for a character, so that it falls to whatever is the other way. (0, 1, 0) sets it back to the world's. |
| `equipment.cycle` | instant | gameplay / authority_only | `wearer: entity`<br>`group: string` | — | `not_authority`<br>`missing`<br>`not_permitted`<br>`not_equippable`<br>`already_equipped`<br>`no_slot`<br>`not_accepted`<br>`locked`<br>`grant_room`<br>`tag_room`<br>`missing_attribute`<br>`not_maintained`<br>`undeclared`<br>`unmet` | Wears the next entry the group's first slot accepts, in container order. |
| `equipment.equip` | instant | gameplay / authority_only | `wearer: entity`<br>`entry?: entity`<br>`slot?: string`<br>`definition?: data asset (item.definition)` | — | `not_authority`<br>`missing`<br>`not_permitted`<br>`not_equippable`<br>`already_equipped`<br>`no_slot`<br>`not_accepted`<br>`locked`<br>`grant_room`<br>`tag_room`<br>`missing_attribute`<br>`not_maintained`<br>`undeclared`<br>`unmet` | Wears an entry in the slots its item occupies: the entry named, else the wearer's first of the item named. |
| `equipment.unequip` | instant | gameplay / authority_only | `wearer: entity`<br>`slot: string`<br>`force: bool = false` | — | `not_authority`<br>`missing`<br>`not_permitted`<br>`not_equippable`<br>`already_equipped`<br>`no_slot`<br>`not_accepted`<br>`locked`<br>`grant_room`<br>`tag_room`<br>`missing_attribute`<br>`not_maintained`<br>`undeclared`<br>`unmet` | Takes off what a slot holds. |
| `fluid.solidify` | instant | gameplay / authority_only | `solid: asset (Scene)`<br>`point: vector3`<br>`radius: float [0 ..]` | — | — | Turns the surface of a fluid solid around a point, as a prefab describes. What is solid already starts its time again, and what somebody is in stays fluid. |
| `interact.use` | instant | gameplay / authority_only | `activator: entity`<br>`range: float [0 ..]`<br>`origin?: held vector3`<br>`direction?: vector3` | — | — | Uses the one thing the activator points at: the first body its aim strikes within range, when that entity answers interact.use. Reaches through one world link. Trigger volumes are passed through. Authority only. |
| `inventory.drop` | instant | gameplay / authority_only | `entry: entity`<br>`at?: vector3`<br>`force: bool = false`<br>`keep: bool = true` | — | `not_authority`<br>`missing`<br>`not_accepted`<br>`container_full`<br>`too_deep`<br>`not_permitted`<br>`withheld`<br>`no_zone` | Takes an entry out of its container into a pickup, in the zone its holder is in. |
| `inventory.give` | instant | gameplay / authority_only | `into: entity`<br>`definition: data asset (item.definition)`<br>`count: int = 1 [1 .. 4294967295]` | `entity` | `not_authority`<br>`missing`<br>`not_accepted`<br>`container_full`<br>`too_deep`<br>`not_permitted`<br>`withheld` | Puts units of an item into a container, all or none of them. |
| `inventory.remove` | instant | gameplay / authority_only | `entry: entity`<br>`count: int = 0 [0 .. 4294967295]`<br>`force: bool = false` | — | `not_authority`<br>`missing`<br>`withheld` | Takes units of an entry out of the World; an entry left with none goes, and what wore it lets it go as it does a spent one. |
| `inventory.take` | instant | gameplay / authority_only | `pickup: entity`<br>`into: entity` | `entity` | `not_authority`<br>`missing`<br>`not_accepted`<br>`container_full`<br>`too_deep`<br>`not_permitted`<br>`withheld` | Takes a pickup into a container; the pickup goes. |
| `inventory.transfer` | instant | gameplay / authority_only | `entry: entity`<br>`into: entity`<br>`count: int = 0 [0 .. 4294967295]`<br>`force: bool = false` | — | `not_authority`<br>`missing`<br>`not_accepted`<br>`container_full`<br>`too_deep`<br>`not_permitted`<br>`withheld` | Moves an entry, or part of a stack, into a container. |
| `inventory.use` | instant | gameplay / authority_only | `entry: entity`<br>`user?: entity` | — | `not_authority`<br>`missing`<br>`not_accepted`<br>`container_full`<br>`too_deep`<br>`not_permitted`<br>`withheld` | Runs the item's use, with the entry as its source, in the next ability pass. |
| `joint.motor_hold` | lease | gameplay / authority_only | `joint: entity`<br>`mode: choice(off, velocity, position)`<br>`target: float = 0`<br>`strength?: float [0 ..]` | — | `no_motor`<br>`out_of_range` | Drives a hinge or a slider while held, over its own motor, which takes over again when it is let go. The latest to hold a joint drives it. |
| `joint.set_motor` | instant | gameplay / authority_only | `joint: entity`<br>`mode: choice(off, velocity, position)`<br>`target: float = 0`<br>`strength?: float [0 ..]` | — | `no_motor`<br>`out_of_range` | Sets the motor of a hinge or a slider. It stays as set, through a save too. |
| `line.cut` | instant | gameplay / authority_only | `instigator: entity` | — | — | Ends every line the instigator has out, where it is, striking nothing more. |
| `line.extend` | lease, completes | gameplay / authority_only | `instigator: entity`<br>`line: asset (Scene)`<br>`projectile: asset (Scene)`<br>`at?: vector3`<br>`keep?: bool`<br>`offset?: vector3` | — | — | Throws a line with a projectile and keeps it out while held. Letting go draws it home. |
| `line.retract` | instant | gameplay / authority_only | `instigator: entity` | — | — | Draws home every kept line the instigator has let go of, stuck or still in the air. |
| `movement.burst` | lease, completes | gameplay / simulation | `target: entity`<br>`direction: vector3`<br>`speed: float = 10 [0 ..]`<br>`seconds: float = 0 [0 ..]`<br>`rises: bool = false` | — | — | Drives the character at a velocity while held, or for a time. |
| `movement.impulse` | instant | gameplay / authority_only | `target: entity`<br>`direction: vector3`<br>`speed: float = 1`<br>`rise: float = 0 [0 ..]`<br>`along_ground: bool = false` | — | — | Adds a velocity to the character's, on top of whatever it was moving at: a shove. |
| `movement.launch` | instant | gameplay / authority_only | `target: entity`<br>`direction: vector3`<br>`speed: float = 10 [0 ..]`<br>`rise: float = 0 [0 ..]` | — | — | Sets the character moving at a velocity, whatever it was moving at; it keeps that momentum afterwards. |
| `movement.mode` | lease | gameplay / simulation | `target: entity`<br>`mode: string` | — | — | Puts the character in a locomotion mode while held. |
| `movement.tether` | lease, completes | gameplay / simulation | `target: entity`<br>`anchor?: entity`<br>`point?: vector3`<br>`length: float = 2 [0 ..]`<br>`speed: float = 12 [0 ..]`<br>`until?: vector3` | — | — | Pulls the character toward an anchor once it is farther away than the rope. |
| `navigation.approach` | instant | gameplay / authority_only | `target: entity`<br>`subject: entity`<br>`follow: bool = false`<br>`arrive_radius: float = 0 [0 ..]`<br>`speed: float = 1 [0 ..]` | — | — | Sends the agent to an entity, replacing any order it has. |
| `navigation.move_to` | instant | gameplay / authority_only | `target: entity`<br>`point: vector3`<br>`arrive_radius: float = 0 [0 ..]`<br>`speed: float = 1 [0 ..]` | — | — | Sends the agent to a point, replacing any order it has. |
| `navigation.stop` | instant | gameplay / authority_only | `target: entity` | — | — | Ends the agent's order; it stands where it is. |
| `pawn.return_to_start` | instant | gameplay / authority_only | `target: entity` | — | — | Puts a character back on its level's player start, at rest. |
| `perception.stimulus` | instant | gameplay / authority_only | `source?: entity`<br>`position?: vector3`<br>`radius: float [0 ..]`<br>`only?: entity`<br>`kind?: tag` | — | — | Something hearing picks up: a shot, a footstep, a hit. Heard by every ear within its radius, or by one observer alone. |
| `presentation.attach` | lease | cosmetic / presentation | `target: entity`<br>`socket: string`<br>`mesh: asset (StaticMesh)`<br>`material: asset (Material)`<br>`position?: vector3`<br>`rotation?: vector3`<br>`cast_shadows: bool = true` | — | — | Shows a mesh at a socket of the target while held. |
| `presentation.light` | lease | cosmetic / presentation | `target: entity`<br>`socket?: string`<br>`position?: vector3`<br>`color: vector3`<br>`intensity: float [0.001 ..]`<br>`range: float [0.001 ..]`<br>`peak_scale: float = 1 [1 ..]`<br>`pulse_seconds: float = 0 [0 ..] (s)`<br>`attack: float = 0 [0 ..] (s)`<br>`release: float = 0 [0 ..] (s)`<br>`packs_first: bool = false` | — | — | Shows a point light on the target while held, then fades it out. |
| `projectile.launch` | instant | gameplay / authority_only | `instigator: entity`<br>`projectile: asset (Scene)`<br>`origin?: held vector3`<br>`direction?: vector3`<br>`spread: float = 0 [0 ..]`<br>`speed_scale: float = 1 [0 ..]`<br>`magnitude: float = 0 [0 ..]`<br>`splash_scale: float = 1 [0 ..]` | — | — | Launches a projectile prefab from the instigator's aim, or from an origin along a direction. The authority flies it and decides what it strikes. |
| `responses.disable` | instant | gameplay / authority_only | `entity: entity`<br>`binding: string = ""` | — | — | Stops a binding responding until it is enabled. |
| `responses.enable` | instant | gameplay / authority_only | `entity: entity`<br>`binding: string = ""` | — | — | Lets a binding respond again. |
| `runtime.resume` | instant | gameplay / authority_only | — | — | — | Closes the application shell and resumes local play. |
| `save.copy` | instant | gameplay / authority_only | `from: string`<br>`to: string` | — | `busy` | Writes one slot with what another holds, its backup included. |
| `save.delete` | instant | gameplay / authority_only | `slot: string` | — | `busy` | Deletes a slot's save and its backup. |
| `save.restore` | instant | gameplay / authority_only | `slot: string = ""` | — | `busy`<br>`not_authority`<br>`in_session` | Loads the saved level again and puts back what the save kept. |
| `save.write` | instant | gameplay / authority_only | `slot: string = ""`<br>`arrival?: entity` | — | `busy`<br>`nothing_loaded`<br>`not_authority`<br>`in_session`<br>`no_arrival` | Writes how the world differs from its authored content. |
| `scene.spawn` | instant | gameplay / authority_only | `scene: asset (Scene)`<br>`at: entity` | — | `no_place`<br>`no_zone` | Makes a scene that stays and is saved with the zone it stands in. The scene has one entity at its top. Scene spawned is announced at the same entity once it is here. |
| `scene.spawn_hold` | lease, completes | gameplay / authority_only | `scene: asset (Scene)`<br>`at: entity` | — | `no_place`<br>`no_zone` | Makes a scene that is there while held. Complete once everything at its top is gone, and failed if it cannot be made or its zone unloads. Letting go removes what is left. |
| `seat.enter` | instant | gameplay / authority_only | `occupant: entity`<br>`seat: entity` | — | `not_character`<br>`already_seated`<br>`no_seat`<br>`taken` | Sits a character down, facing the way the seat does. |
| `seat.leave` | instant | gameplay / authority_only | `occupant: entity` | — | `not_seated`<br>`no_room` | Puts who sits beside what the seat is in, at the speed that goes. |
| `strike.area` | instant | gameplay / authority_only | `instigator: entity`<br>`point: vector3`<br>`radius: float [0.001 ..] (m)`<br>`effect: data asset (effect.definition)`<br>`normal?: vector3`<br>`scale: float = 1 [0 ..]`<br>`needs_sight: bool = true`<br>`strikes_instigator: bool = false`<br>`cue?: tag` | — | — | Applies an effect to everything within a radius of a point, as a splash does, pushing outward from it. Not a strike of each: nothing is told projectile.hit. |
| `strike.trace` | instant | gameplay / authority_only | `instigator: entity`<br>`effect: data asset (effect.definition)`<br>`range: float [0.001 .. 10000] (m)`<br>`spread: float = 0 [0 .. 90] (degrees)`<br>`kind?: tag`<br>`cue?: tag`<br>`impact_cue?: tag`<br>`hit_scale_query?: string` | — | — | Strikes the first thing a ray from the instigator's aim meets, scattered within the spread, through a world link for one hop. |
| `tags.grant` | instant | gameplay / authority_only | `target: entity`<br>`tag: tag`<br>`stacks: int = 1 [1 .. 65535]` | — | — | Gives the target stacks of a tag it keeps and saves; an entity with no tags gains them. |
| `tags.revoke` | instant | gameplay / authority_only | `target: entity`<br>`tag: tag`<br>`stacks: int = 1 [1 .. 65535]` | — | — | Takes stacks of a tag the target keeps; never what an effect or ability holds. |
| `time.scale` | lease | gameplay / simulation | `target: entity`<br>`scale: float [0.01 .. 4]` | — | — | Runs an actor's time faster or slower while held: its movement, effects, phases and animation. |
| `trigger.interact` | instant | gameplay / authority_only | `activator: entity` | — | — | Interacts with every trigger volume the activator stands in. |
| `vehicle.flip_upright` | instant | gameplay / authority_only | `vehicle: entity` | — | `not_made`<br>`weightless` | Tosses a vehicle that has rolled over, so that it turns in the air and lands on its wheels. |
| `vfx.attach` | lease | cosmetic / presentation | `effect: data asset (particle.effect)`<br>`target: entity`<br>`socket?: string`<br>`position?: vector3`<br>`rotation?: vector3`<br>`space: choice(world, local) = "world"`<br>`on_release: choice(expire, destroy, continue) = "expire"`<br>`on_target_lost: choice(expire, destroy, continue) = "expire"`<br>`seed: int = 0` | — | — | Plays a particle effect on the target, following it or one of its sockets, while held. |
| `vfx.beam` | instant | cosmetic / presentation | `from: entity`<br>`point: vector3`<br>`mesh: asset (StaticMesh)`<br>`material: asset (Material)`<br>`socket?: string`<br>`offset?: vector3`<br>`width: float = 0.0625 [0.001 ..] (m)`<br>`seconds: float = 0.125 [0.001 ..] (s)`<br>`fade: float = 0 [0 ..] (s)` | — | — | Shows a beam from a socket of `from` to a point, for a moment. |
| `vfx.beam_hold` | lease, updates | cosmetic / presentation | `from: entity`<br>`mesh: asset (StaticMesh)`<br>`material: asset (Material)`<br>`end_follows: choice(point, target, aim) = "point"`<br>`point?: vector3`<br>`end_target?: entity`<br>`range: float = 30 [0.001 ..] (m)`<br>`socket?: string`<br>`offset?: vector3`<br>`width: float = 0.0625 [0.001 ..] (m)`<br>`end_effect?: data asset (particle.effect)`<br>`attack: float = 0 [0 ..] (s)`<br>`release: float = 0 [0 ..] (s)` | — | — | Shows a beam from a socket of `from` while held; changed arguments move it without starting it again. |
| `vfx.emit` | instant | cosmetic / presentation | `effect: data asset (particle.effect)`<br>`point: vector3`<br>`normal?: vector3`<br>`seed: int = 0`<br>`scale: float = 1 [0.01 .. 1]` | — | — | Plays a particle effect once, where it is told; it ends by itself, so an endless effect is refused. |

## Queries

| Query | Arguments | Result | Description |
|---|---|---|---|
| `attribute.fraction` | `target: entity`<br>`attribute: string` | `float` | An attribute as a share, 0 to 1, of the attribute declared to bound it, as Health is of MaxHealth; unavailable without both. |
| `carry.body` | `carrier: entity` | `entity` | What the carrier carries; unavailable when that is nothing. |
| `carry.carrying` | `carrier: entity` | `bool` | Whether the carrier carries anything. |
| `claims.count` | `group: tag`<br>`claim: tag` | `int` | How many places in a group's claim are held. |
| `claims.held` | `holder: entity`<br>`group: tag`<br>`claim: tag` | `bool` | Whether the entity holds a place in a group's claim. |
| `counter.value` | `name: tag`<br>`holder?: entity` | `int` | A named number; zero when it was never set. |
| `decision.allies.bearing` | `agent: entity` | `{position: vector3, forward: vector3, entity: entity}` | The way the allies' places lie from the target, which a flank goes around; unavailable when they lie on every side. |
| `decision.allies.count` | `agent: entity`<br>`kind: choice(any, own, other) = "any"`<br>`view: choice(any, seen, unseen) = "any"`<br>`target_within: float = 0 [0 ..] (m)` | `int` | How many of the agent's group are in this fight near it. |
| `decision.allies.count_running` | `agent: entity`<br>`tag: tag`<br>`kind: choice(any, own, other) = "any"` | `int` | How many of its allies are running a tactic carrying the tag. |
| `decision.allies.nearest_target` | `agent: entity`<br>`kind: choice(any, own, other) = "any"`<br>`view: choice(any, seen, unseen) = "any"`<br>`target_within: float = 0 [0 ..] (m)` | `vector3` | Where the ally nearest the target stands; unavailable when no ally qualifies. |
| `decision.allies.places` | `agent: entity`<br>`kind: choice(any, own, other) = "any"`<br>`view: choice(any, seen, unseen) = "any"`<br>`target_within: float = 0 [0 ..] (m)` | `array of vector3` | Where each ally is headed, or stands. |
| `decision.allies.seconds_since_seen` | `agent: entity` | `float (s)` | Seconds since the agent or any ally saw its own target; 1000 if none has. |
| `decision.allies.share_arrived` | `agent: entity`<br>`tag: tag`<br>`within: float = 2 [0 ..] (m)` | `float` | The share of the agent and its allies, 0 to 1, that have reached where a tactic carrying the tag sent them, while they run it or as it ends. |
| `decision.allies.target_distance` | `agent: entity`<br>`kind: choice(any, own, other) = "any"`<br>`view: choice(any, seen, unseen) = "any"`<br>`target_within: float = 0 [0 ..] (m)` | `float (m)` | Metres from the target to the ally nearest it; unavailable when no ally qualifies. |
| `decision.arrived` | `agent: entity`<br>`within: float = 2 [0 ..] (m)` | `bool` | Whether the agent stands where its current option goes, height aside. |
| `decision.contact_ahead` | `agent: entity`<br>`seconds: float = 2 [0 ..] (s)` | `{position: vector3, forward: vector3, entity: entity}` | Where a lost target would be had it kept going, for up to the seconds. |
| `decision.destination` | `agent: entity` | `vector3` | Where the agent's current option goes; unavailable when nowhere. |
| `decision.engaged` | `agent: entity` | `bool` | Whether the agent has known of a target, which it goes on pursuing after memory lets go. |
| `decision.has_target` | `agent: entity` | `bool` | Whether the agent has a target it remembers. |
| `decision.known_position` | `agent: entity` | `vector3` | Where the agent last knew its target to be. |
| `decision.option_seconds` | `agent: entity` | `float (s)` | Seconds the agent has held its current option. |
| `decision.position_quality` | `agent: entity` | `float` | What the place the agent goes to scored when it was chosen; 0 with none, or once it is stale. |
| `decision.predicted_position` | `agent: entity`<br>`seconds: float = 1.2 [0 ..] (s)` | `vector3` | Where the target will be in the seconds if it keeps going, stopping at walls and ledges. |
| `decision.running_tactic` | `agent: entity`<br>`tag: tag` | `bool` | Whether the agent is running a tactic carrying the tag. |
| `decision.seconds_since_contact` | `agent: entity` | `float (s)` | Seconds since the agent last knew where its target was; unavailable until it has known. |
| `decision.seconds_since_tactic` | `agent: entity`<br>`tag: tag` | `float (s)` | Seconds since a tactic carrying the tag last ended; 1000 if none has, or while one runs, so its own start cannot rule it out. |
| `decision.seconds_unseen_by_target` | `agent: entity` | `float (s)` | Seconds since the agent's target last saw it. |
| `decision.sees_target` | `agent: entity` | `bool` | Whether the agent sees its target this tick; hearing it is not enough. |
| `decision.state_seconds` | `agent: entity` | `float (s)` | Seconds the agent has been in its state; unavailable until it first decides. |
| `decision.target` | `agent: entity` | `entity` | The agent's current target. |
| `decision.target_closing_speed` | `agent: entity` | `float` | How fast the agent remembers its target coming at it, in metres a second; negative is going away. |
| `decision.target_distance` | `agent: entity` | `float` | Metres to where the agent remembers its target. |
| `decision.target_height` | `agent: entity` | `float` | Metres the agent remembers its target above it; negative is below. |
| `decision.target_on_left` | `agent: entity` | `bool` | Whether the agent's remembered target is to its left. |
| `decision.target_point` | `agent: entity` | `{position: vector3, forward: vector3, entity: entity}` | The target itself while the agent sees it; otherwise where it was last known to be, facing as it faced then. |
| `decision.target_speed` | `agent: entity` | `float` | How fast the agent remembers its target moving, in metres a second. |
| `decision.target_within` | `agent: entity`<br>`distance: float (m)` | `bool` | Whether the agent remembers its target within the distance. |
| `decision.visited_places` | `agent: entity` | `array of vector3` | The places the agent's group has reached in the last half minute. |
| `entity.gravity` | `target: entity` | `{down: vector3, strength: float = 0, is_the_worlds: bool = true, changed?: {cause: string, source?: entity, tick: int = 0, up_before: vector3}}` | Which way is down for an entity, how hard it pulls in metres per second squared, whether that way is the world's, and who last turned it. |
| `equipment.in_slot` | `wearer: entity`<br>`slot: string` | `entity` | The entry a slot holds. |
| `equipment.sources` | `wearer: entity`<br>`tag: tag` | `array of entity` | Every entry worn whose item carries a tag. |
| `inventory.count` | `container: entity`<br>`definition?: data asset (item.definition)`<br>`tag?: tag`<br>`within: bool = false` | `int` | How many units a container holds, spent entries not counted. |
| `inventory.entry` | `container: entity`<br>`definition?: data asset (item.definition)`<br>`tag?: tag`<br>`within: bool = false`<br>`last: bool = false` | `entity` | Searches a container, in its order, for the first unspent entry of an item or carrying a tag, or the last with 'last'. Not the entry a give made: that is the give's result. |
| `inventory.property` | `entry: entity`<br>`property: tag` | `float` | The number an entry's item states for a property; unavailable when it states none, or a value that is not a number. |
| `inventory.total` | `container: entity`<br>`property: tag`<br>`definition?: data asset (item.definition)`<br>`tag?: tag`<br>`within: bool = false` | `float` | Over a container's matching unspent entries, the sum of each entry's count times the number its item states for a property; an item stating none adds nothing. |
| `joint.position` | `joint: entity` | `float` | How far a hinge has turned, in degrees, or a slider has moved, in metres, from where it was placed. No answer for another kind, a broken joint, or one whose ends are not here. |
| `line.anchor` | `instigator: entity` | `vector3` | Where the line the instigator is holding is anchored; unavailable when none is. |
| `line.anchored` | `instigator: entity` | `bool` | Whether the instigator is holding a line anchored. |
| `line.anchored_within` | `instigator: entity`<br>`point: vector3`<br>`distance: float` | `bool` | Whether the instigator is holding a line anchored within a distance of a point. |
| `navigation.crossing_anchor` | `agent: entity` | `vector3` | The point the crossing it is making by ability hangs from; unavailable when none. |
| `navigation.crossing_exit` | `agent: entity` | `vector3` | Where the agent's centre stands at the end of the crossing it is making by ability. |
| `navigation.crossing_release` | `agent: entity` | `vector3` | Where along its rope the agent lets go to drop onto the exit. |
| `navigation.crossing_start` | `agent: entity` | `vector3` | Where the agent's centre stands to begin the crossing it is making by ability. |
| `navigation.failure` | `agent: entity` | `choice(none, no_zone, zone_unavailable, profile_unavailable, start_off_navigation, destination_off_navigation, destination_in_other_zone, no_path, search_limit_reached, route_too_long, target_lost, stuck, traversal_failed, traversal_unsupported, taken_over_by_input, not_along_world_up)` | Why the agent's latest order failed; none while it has not. |
| `navigation.order_over` | `agent: entity` | `bool` | Whether the agent has no order under way: it arrived, failed, was cancelled or was never given one. |
| `navigation.phase` | `agent: entity` | `choice(idle, planning, moving, traversing, holding, arrived, failed, cancelled, held_at_zone_edge)` | Where the agent's latest order stands. |
| `navigation.remaining` | `agent: entity` | `float` | Metres of route the agent still has to walk; unavailable until its latest order is planned. |
| `perception.last_seen_position` | `observer: entity`<br>`subject: entity` | `vector3` | Where the observer last sensed the subject, not where it is now. |
| `perception.last_seen_velocity` | `observer: entity`<br>`subject: entity` | `vector3` | The subject's velocity as the observer last measured it; zero when it could not. |
| `perception.nearest_remembered_tagged` | `observer: entity`<br>`tag: tag` | `entity` | The closest remembered position of something alive carrying the tag. |
| `perception.nearest_seen_tagged` | `observer: entity`<br>`tag: tag` | `entity` | The closest thing carrying the tag that the observer saw this tick, by sight alone. |
| `perception.remembers` | `observer: entity`<br>`subject: entity` | `bool` | Whether the observer's memory holds the subject. |
| `perception.seconds_since_seen` | `observer: entity`<br>`subject: entity` | `float (s)` | Seconds since the observer last sensed the subject. |
| `perception.seconds_tracked` | `observer: entity`<br>`subject: entity` | `float (s)` | Seconds the observer has sensed the subject without a lapse. |
| `perception.sees` | `observer: entity`<br>`subject: entity` | `bool` | Whether the observer saw the subject this tick, by sight alone. Unavailable when its sight scan did not finish. |
| `perception.sees_tagged` | `observer: entity`<br>`tag: tag` | `bool` | Whether the observer saw anything carrying the tag, or a tag beneath it, this tick, by sight alone. Unavailable when its sight scan did not finish. |
| `physics.clear_path` | `from: vector3`<br>`to: vector3`<br>`radius: float [0 ..]`<br>`height: float [0 ..]`<br>`ignore?: entity`<br>`profile?: string` | `bool` | Whether a line, or an upright capsule centred on it, reaches the end without meeting anything solid. Characters and triggers do not count. |
| `physics.overlap` | `position: held vector3`<br>`radius: float [0.001 ..]`<br>`ignore?: entity`<br>`profile?: string` | `array of entity` | Every entity whose body overlaps a sphere. The ignored entity is taken for whoever holds the position: within 2.5 m of it, a position past a link's opening that it is not through is on the far side. Leave ignore out for a point a trace struck past a link, which is there already. |
| `physics.trace` | `origin: held vector3`<br>`direction: vector3`<br>`range: float [0 ..]`<br>`ignore?: entity`<br>`profile?: string` | `{hit: bool = false, entity: entity, point: vector3, normal: vector3, link: entity, surface: tag, region: tag}` | The first body a ray strikes, through a world link for one hop. The ignored entity is taken for whoever holds the origin: within 2.5 m of it, an origin past a link's opening that it is not through starts on the far side. |
| `seat.seated` | `occupant: entity` | `bool` | Whether it sits in a seat. |
| `sensor.occupants` | `sensor: entity`<br>`tag?: tag` | `int` | How many things are inside a sensor volume now. Not known until it has looked, nor while something that was inside is still on its way back after a load. |
| `vehicle.engine_speed` | `vehicle: entity` | `float` | Turns a minute. |
| `vehicle.gear` | `vehicle: entity` | `int` | The gear it is in: 0 in neutral, below zero in reverse. |
| `vehicle.lean` | `vehicle: entity` | `float` | Degrees from upright: 90 on its side and 180 on its back. |
| `vehicle.speed` | `vehicle: entity` | `float` | Metres a second forward over what its wheels stand on, below zero backward. |

## Events

| Event | Source | Payload | Instigator | Description |
|---|---|---|---|---|
| `attribute.crossed` | — | `attribute: string`<br>`threshold: float`<br>`before: float`<br>`after: float`<br>`direction: choice(fell, rose)`<br>`instigator: entity` | instigator | One of this entity's attributes passed a threshold its declaration names. |
| `carry.ended` | — | `carrier: entity`<br>`body: entity`<br>`reason: choice(too_far, parted, gone)` | — | This was carried, or was carrying, and the body was let go without being dropped. |
| `counter.changed` | — | `name: tag`<br>`value: int [-2147483648 .. 2147483647]`<br>`holder: entity` | — | A named number took a new value, zero when unset. |
| `interact.use` | — | `activator: entity` | activator | Someone used this: it was the first thing their aim struck, within their reach. |
| `joint.broken` | — | `a: entity`<br>`b: entity` | — | This joint carried more than it can and let go, or a portal parted its ends. |
| `link.crossed` | — | `instigator: entity` | instigator | Someone passed through this link. Heard at both of its apertures, and once by what listens anywhere. |
| `logic.signalled` | — | `signal: tag`<br>`instigator: entity` | instigator | A graph or a response signalled the graph on this entity. |
| `navigation.arrived` | sencha.navigation.agent | `subject: entity` | — | This agent reached where it was sent. |
| `navigation.failed` | sencha.navigation.agent | `reason: choice(none, no_zone, zone_unavailable, profile_unavailable, start_off_navigation, destination_off_navigation, destination_in_other_zone, no_path, search_limit_reached, route_too_long, target_lost, stuck, traversal_failed, traversal_unsupported, taken_over_by_input, not_along_world_up)`<br>`subject: entity` | — | This agent cannot reach where it was sent, and has given up. |
| `projectile.hit` | — | `instigator: entity`<br>`projectile: entity`<br>`kind: tag`<br>`point: vector3`<br>`normal: vector3`<br>`region: tag`<br>`surface: tag` | instigator | A projectile struck this entity directly. Splash is not a strike. |
| `scene.spawn_failed` | — | — | — | A scene spawned at this entity could not be made. The log says why. |
| `scene.spawned` | — | `root: entity` | — | A scene spawned at this entity is here now. |
| `sensor.enter` | — | `activator: entity` | activator | Something entered the volume. |
| `sensor.exit` | — | `activator: entity` | activator | Something left the volume. |
| `sensor.interact` | — | `activator: entity` | activator | Something inside the volume asked to interact. |
| `sensor.stay` | — | `activator: entity` | activator | Something is inside the volume: every sample, its entry included. |
