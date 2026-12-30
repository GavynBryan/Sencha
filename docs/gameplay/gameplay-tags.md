# Gameplay tags

A gameplay tag is a dotted name, `lf.region.head`, that components, abilities, effects and rules agree on. The engine
gives no tag a meaning. `GameplayTagRegistry` holds the names a World knows and the hierarchy the dots spell;
an id is the order a name was registered in, so files and saves hold names.

## Declaring one

The engine and a game module register the tags their code uses. Every other tag is declared by content, in a data
asset of type `gameplay.tag_declarations`:

```json
{ "type": "gameplay.tag_declarations", "version": 1, "data": { "tags": [ "lf.archetype.threader" ] } }
```

A project may have any number of these files, and a tag in one is declared for all. Declaring a tag declares its
parents. `replicate_to_all` lists the tags every machine is told of, not only the owner's.

## One that is not declared

A misspelt name looks exactly like a new one, so nothing is declared by being used:

- The game does not take it. An undeclared tag an object carries is dropped, and one in a component's own field, such as
  a sensing group, refuses the scene. The log says which.
- A cook and an opened scene warn of each one the scene names.
- A definition says it cannot resolve the name, each kind in its own way.

A scene open in Kyusu keeps such a tag, so that saving the scene does not lose it. That is what
`GameplayTagRegistry::KeepUndeclaredReads` is for; `IsDeclared` tells the two apart.

## Declaring one where it is named

A tag field of a component has **Find or Name** beside its list, and an object's own tags have **Grant Tag**. Both list
the known tags, narrow as you type, and offer what you typed when no tag is called that. Naming a tag there
does not declare it.

Kyusu says which names are undeclared beside whatever names them, under **Undeclared tags**: on a data document's
sheet, and on the card of the object selected in a level or a prefab. Each has **Declare in**, which offers the project's
declaration files, or a new `data/tags.sdata` when there are none. Declaring is an edit of that file's document, as if
the tag were typed into it: it counts at once, undo takes it back, and Save All and Play save it, whether or not a tab shows the file. The animation
editor's **Declare Names Beside the Rig** does the same for every name a rig's content is missing. A tag declared while a
level is open is offered in it at once.

Each undeclared name is a problem too, at the place that names it. Only what is known to be a tag is looked at: a
field that holds one, and `tag`, `all`, `any` and `none` among a rule's arguments. A name kept as plain text, such as
an argument under another key, is not. Neither are the profile of a `NavAgent`, which names a build profile of the
project's navigation settings, and the traversal of a `NavLink`, which names one the engine or a game module registers
with the code that performs it.

A component's tag that is not optional, such as an `ObservationSharing`'s group, is a problem while none is chosen. An
`abstract` prefab may leave it open: what is made from it chooses (`UnchosenEntityTags`).

`TagDeclarations` (`editor/common/src/vocabulary/`) answers what is declared and writes the declaration;
`UndeclaredTagRows` is the section both cards show. `UndeclaredDataTags` finds the names in a data document by its schema,
and `UndeclaredEntityTags` finds them on a scene's entities.
