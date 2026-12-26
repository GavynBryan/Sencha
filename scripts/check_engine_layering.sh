#!/usr/bin/env bash
#
# Engine layering guards, enforced as a source scan so ownership cannot silently
# regress. Same form as check_editor_layering.sh: a ctest that fails on a
# violation and names the file.
#
# The rules here are about which layer owns a decision, not about which names are
# allowed. Each one records a boundary that took work to establish:
#
#   A. The engine knows no game. Nothing under engine/, example/, or editor/ may
#      include a game module's sources. A template is the engine's consumer, and
#      the engine never observes one.
#
#   B. Content mounting is an asset-layer concern. ContentMount fills an asset
#      registry and nothing else, so it must not reach into the application,
#      world, or configuration layers -- the editor calls it without any of them.
#
#   The rest are per-layer include-direction rules, each explained where it
#   is checked.
#
# Usage: check_engine_layering.sh <source-root>

set -uo pipefail

ROOT="${1:-.}"
ENGINE="$ROOT/engine"
status=0

# Greps for a pattern but drops comment-only lines, so prose mentioning a
# forbidden name is not flagged.
check() {
    local desc="$1" pattern="$2"
    shift 2
    local hits
    hits="$(grep -rnE "$pattern" "$@" 2>/dev/null \
            | grep -vE ':[0-9]+:[[:space:]]*(//|\*|/\*)')"
    if [ -n "$hits" ]; then
        echo "VIOLATION: $desc"
        echo "$hits"
        echo
        status=1
    fi
}

# As check, but a hit that also matches `allowed` is not one.
check_except() {
    local desc="$1" pattern="$2" allowed="$3"
    shift 3
    local hits
    hits="$(grep -rnE "$pattern" "$@" 2>/dev/null \
            | grep -vE ':[0-9]+:[[:space:]]*(//|\*|/\*)' \
            | grep -vE "$allowed")"
    if [ -n "$hits" ]; then
        echo "VIOLATION: $desc"
        echo "$hits"
        echo
        status=1
    fi
}

# A. No engine, example, or editor source includes a game module's sources. The
# game directories are named explicitly rather than by wildcard so that adding a
# game is a deliberate edit here.
for tree in "$ENGINE" "$ROOT/cook" "$ROOT/level" "$ROOT/example" "$ROOT/editor"; do
    [ -d "$tree" ] || continue
    check "engine-side code includes a game module's sources ($tree)" \
          '#[[:space:]]*include[[:space:]]*["<]([^">]*/)?(template|templates)/' \
          "$tree"
done

# B. The participant layer publishes identity: who is here, and which entity
# each of them drives. What a game switches on because of that -- whose look
# input a body takes, which camera follows -- is the game's composition rule,
# so nothing here may reach into controller/, camera/, net/, or zone/.
check "participant/ reaches into a layer that consumes it" \
      '#[[:space:]]*include[[:space:]]*["<]([^">]*/)?(controller|camera|net|zone)/' \
      "$ENGINE/include/participant" "$ENGINE/src/participant"

# C. The camera layer is a component and a query. How a camera is placed, what
# it follows, whose input turns it -- all of that is a game's, so camera/ may
# not read controller, input, movement, or participant state.
check "camera/ encodes a camera policy" \
      '#[[:space:]]*include[[:space:]]*["<]([^">]*/)?(controller|input|movement|participant)/' \
      "$ENGINE/include/camera" "$ENGINE/src/camera"

# D. A loaded level publishes content and stops there. Including camera,
# participant, or input headers would mean it had started deciding what a game
# does with what it loaded, which is the boundary this whole split is about.
check "LoadedLevel decides what a game does with a level" \
      '#[[:space:]]*include[[:space:]]*["<]([^">]*/)?(camera|participant|input|controller)/' \
      "$ENGINE/include/app/LoadedLevel.h" \
      "$ENGINE/src/app/LoadedLevel.cpp"

# E. The content mount is an asset-layer primitive. It takes a RuntimeAssets&
# and an already-resolved root; anything it needed from app/, world/, or
# core/config/ would be a decision it is not entitled to make.
check "ContentMount reaches outside the asset layer" \
      '#[[:space:]]*include[[:space:]]*["<]([^">]*/)?(app|world|core/config)/' \
      "$ENGINE/include/assets/runtime/ContentMount.h" \
      "$ENGINE/src/assets/runtime/ContentMount.cpp"

# F. Where a body comes from is decided above both participant/ and
# runtime/spawn/. The participant layer binds whatever it is handed and never
# learns that it was a scene spawn; the spawn service publishes groups and never
# learns that one was a body. participant_spawn/ is the one place both are
# known, and it knows nothing else: no session, no camera, no input, no zone.
check "participant/ learns how a body is produced" \
      '#[[:space:]]*include[[:space:]]*["<]([^">]*/)?(runtime/spawn|world/scene|participant_spawn|app)/' \
      "$ENGINE/include/participant" "$ENGINE/src/participant"
check "runtime/spawn/ learns what a participant is" \
      '#[[:space:]]*include[[:space:]]*["<]([^">]*/)?(participant|participant_spawn)/' \
      "$ENGINE/include/runtime/spawn" "$ENGINE/src/runtime/spawn"
check "participant_spawn/ decides a game policy" \
      '#[[:space:]]*include[[:space:]]*["<]([^">]*/)?(net|camera|controller|input|zone|core/config|app)/' \
      "$ENGINE/include/participant_spawn" "$ENGINE/src/participant_spawn"

# G. Spatial queries read world state and answer; they never act on it or
# present it. Candidate evaluation composes navigation, physics and ECS reads,
# so movement, abilities, rendering, networking and the app layer stay out.
# The sight test is a physics ray with a view cone and needs nothing else.
check "spatial/candidates/ acts on or presents what it evaluates" \
      '#[[:space:]]*include[[:space:]]*["<]([^">]*/)?(app|graphics|render|net|movement|abilities|anim|controller|camera|ui)/' \
      "$ENGINE/include/spatial/candidates" "$ENGINE/src/spatial/candidates"
check "spatial/sight/ reaches beyond physics and math" \
      '#[[:space:]]*include[[:space:]]*["<]([^">]*/)?(app|graphics|render|net|navigation|movement|abilities|spatial/candidates)/' \
      "$ENGINE/include/spatial/sight" "$ENGINE/src/spatial/sight"
# How sound gets from place to place is asked by what plays it and by what hears
# it, on machines that do only one of the two.
check "spatial/acoustic/ knows who asks it" \
      '#[[:space:]]*include[[:space:]]*["<]([^">]*/)?(audio|perception)/' \
      "$ENGINE/include/spatial/acoustic" "$ENGINE/src/spatial/acoustic"

# H. Perception reports what entities can sense and nothing else: it never
# acts on what it reports, presents it, or reaches into the host. Its world
# drawing goes through the neutral debug-line channels, which know no renderer.
check "perception/ acts on, presents, or hosts what it senses" \
      '#[[:space:]]*include[[:space:]]*["<]([^">]*/)?(app/Engine\.h|graphics|render|net|movement|abilities|anim|controller|camera|ui|navigation|spatial/candidates)/?' \
      "$ENGINE/include/perception" "$ENGINE/src/perception"
check "debug lines reach the renderer" \
      '#[[:space:]]*include[[:space:]]*["<]([^">]*/)?(graphics|render)/' \
      "$ENGINE/include/debug/DebugLines.h" "$ENGINE/src/debug/DebugLines.cpp"

# I. The zone layer decides membership and hunts from docks and what other
# modules tell it through ZoneRules, so zone/ reads no mover's or sensor's
# state. Those modules do not know the zone layer either: physics/ is below it
# (zone/ reads physics/SensorOverlaps.h), and movement and perception report
# nothing to it themselves. Only link traversal, linked queries and the local
# collision sets read a resolved link and the crossing admission, with the ids
# those name, for a link is geometry they move through, query through and cut
# collision around. No further physics/ file joins them: the next one that needs
# a link moves the link record below both layers first (docs/deferred.md, "Link
# records below the zone layer"). zone_rules/ is the one place
# both sides are known, as participant_spawn/ is for bodies, and only the app
# layer installs it.
check "zone/ reads a mover's components" \
      '#[[:space:]]*include[[:space:]]*["<]([^">]*/)?(movement|projectile|navigation|perception|abilities|physics/components|zone_rules)/' \
      "$ENGINE/include/zone" "$ENGINE/src/zone"
check_except "physics/, movement/ or perception/ knows the zone layer" \
      '#[[:space:]]*include[[:space:]]*["<]([^">]*/)?(zone|zone_rules)/' \
      'movement/components/LinkCrossing\.h:[0-9]+:#include[[:space:]]*["<]zone/(CrossingRefusal|WorldPartitionIds)\.h[">]|movement/LinkTraversal\.h:[0-9]+:#include[[:space:]]*["<]zone/WorldPartitionIds\.h[">]|movement/LinkCrossingLog\.h:[0-9]+:#include[[:space:]]*["<]zone/(WorldPartitionIds|ZoneId)\.h[">]|movement/LinkTraversal\.cpp:[0-9]+:#include[[:space:]]*["<]zone/(CrossingAdmission|ResolvedLinks)\.h[">]|movement/StancePastLink\.h:[0-9]+:#include[[:space:]]*["<]zone/WorldConnectionComponents\.h[">]|physics/LinkedPhysicsQueries\.h:[0-9]+:#include[[:space:]]*["<]zone/ResolvedLinks\.h[">]|physics/LocalCollisionSets\.h:[0-9]+:#include[[:space:]]*["<]zone/WorldPartitionIds\.h[">]|physics/LocalCollisionSets\.cpp:[0-9]+:#include[[:space:]]*["<]zone/ResolvedLinks\.h[">]' \
      "$ENGINE/include/physics" "$ENGINE/src/physics" \
      "$ENGINE/include/movement" "$ENGINE/src/movement" \
      "$ENGINE/include/perception" "$ENGINE/src/perception"
check "a module the zone rules compose installs them itself" \
      '#[[:space:]]*include[[:space:]]*["<]([^">]*/)?zone_rules/' \
      "$ENGINE/include/projectile" "$ENGINE/src/projectile" \
      "$ENGINE/include/navigation" "$ENGINE/src/navigation"
check "zone_rules/ decides a game or host policy" \
      '#[[:space:]]*include[[:space:]]*["<]([^">]*/)?(app|net|camera|controller|input|participant|participant_spawn|core/config)/' \
      "$ENGINE/include/zone_rules" "$ENGINE/src/zone_rules"

# J. Physics simulates and answers queries; replication and prediction are
# built on it, never the other way round. physics/ therefore names neither, and
# net/ names nothing of prediction's. net/ reads physics only to know which
# entities are characters when it streams a zone; a second include is a sign
# that replication has started to depend on how bodies are simulated.
check "physics/ reaches up into replication or prediction" \
      '#[[:space:]]*include[[:space:]]*["<]([^">]*/)?(prediction|net)/' \
      "$ENGINE/include/physics" "$ENGINE/src/physics"
check "net/ reaches up into prediction" \
      '#[[:space:]]*include[[:space:]]*["<]([^">]*/)?prediction/' \
      "$ENGINE/include/net" "$ENGINE/src/net"
check_except "net/ depends on how bodies are simulated" \
      '#[[:space:]]*include[[:space:]]*["<]([^">]*/)?physics/' \
      'net/NetZoneStreaming\.cpp:[0-9]+:#include[[:space:]]*["<]physics/components/CharacterController\.h[">]' \
      "$ENGINE/include/net" "$ENGINE/src/net"

# K. The runtime has one simulation world, owned by PhysicsStepSystem, so a
# second PhysicsWorld would be a second set of bodies nothing steps or
# replicates. The editor's animation and particle previews each own a small
# world of their own and never meet a runtime one. Tests and benches are not
# scanned.
check_except "a PhysicsWorld is constructed outside PhysicsStepSystem" \
      '(^|[^:~A-Za-z_])PhysicsWorld([[:space:]]+[A-Za-z_]|[[:space:]]*[({]|>)' \
      'physics/PhysicsStepSystem\.h:[0-9]+:|physics/PhysicsWorld\.(h|cpp):[0-9]+:|authoring/AnimationPreviewSession\.(h|cpp):[0-9]+:|authoring/ParticlePreviewSession\.(h|cpp):[0-9]+:' \
      "$ENGINE" "$ROOT/cook" "$ROOT/level" "$ROOT/app" "$ROOT/editor" "$ROOT/example" "$ROOT/templates"

# L. A vehicle is a body that something drives, so what handles every body, and
# what replays every pawn, knows of none: a special case there would be met by
# each crate and character too. The second rule lists where vehicles are known;
# the directory that gains their prediction joins it.
check "code for every body or pawn names a vehicle" \
      'Vehicle' \
      "$ENGINE/include/physics/RigidBodyBinding.h" "$ENGINE/src/physics/RigidBodyBinding.cpp" \
      "$ENGINE/include/prediction/PawnStateReplay.h" "$ENGINE/src/prediction/PawnStateReplay.cpp"
check_except "a vehicle is named outside the code that is about vehicles" \
      '(^|[^A-Za-z_])((Saved|Wheeled|Tracked|Driven)?Vehicle(Controls|State|Reading|Desc)?)([^A-Za-z_]|$)' \
      'engine/(include|src)/(physics|seat)/' \
      "$ENGINE/include" "$ENGINE/src"

# M. A seat is a link between a body and where it sits. Whose body it is, who is
# told of it and what watches it are for what is built on it.
check "seat/ knows whose body sits, who is told or what watches" \
      '#[[:space:]]*include[[:space:]]*["<]([^">]*/)?(participant|participant_spawn|net|prediction|camera)/' \
      "$ENGINE/include/seat" "$ENGINE/src/seat"

# N. A posed character is animated by anim/ and struck in physics/, and neither
# knows of the other. anatomy/ is above both, as carry/ is above physics/, and
# is where what a bone is made of meets where the bone is. It answers for a
# character's body, not for who plays it, what draws it or what a hit does.
check "anim/ knows what a bone is made of" \
      '#[[:space:]]*include[[:space:]]*["<]([^">]*/)?(physics|anatomy)/' \
      "$ENGINE/include/anim" "$ENGINE/src/anim"
check "physics/ knows what poses a body" \
      '#[[:space:]]*include[[:space:]]*["<]([^">]*/)?(anim|anatomy)/' \
      "$ENGINE/include/physics" "$ENGINE/src/physics"
check "anatomy/ knows who a character is, what draws it or what a hit does" \
      '#[[:space:]]*include[[:space:]]*["<]([^">]*/)?(participant|participant_spawn|net|prediction|camera|render|abilities|projectile)/' \
      "$ENGINE/include/anatomy" "$ENGINE/src/anatomy"

# O. The cook (cook/) is a library over the engine, and the authored level (level/)
# one over both. Neither lower one includes a header above it, and the engine is
# built the same whether or not they exist: the option that builds them would
# otherwise change the module ABI.
headers_under() { (cd "$1" && find . -name '*.h' | sed 's#^\./##; s#\.#\\.#g' | paste -sd'|' -); }
includes_of() { printf '%s' "#[[:space:]]*include[[:space:]]*[\"<]([^\">]*/)?($(headers_under "$1"))[\">]"; }
check "the engine includes a header of the cook" "$(includes_of "$ROOT/cook/include")" "$ENGINE"
check "the engine or the cook includes a header of the authored level" "$(includes_of "$ROOT/level/src")" \
      "$ENGINE" "$ROOT/cook"
check "the authored level includes a header of the editor" \
      "$(includes_of "$ROOT/editor/common/src")|$(includes_of "$ROOT/editor/level_editor/src")|include[[:space:]]*[\"<][^\">]*editor/" \
      "$ROOT/level"
check "the engine depends on whether the cook is built" 'SENCHA_ENABLE_COOK|sencha[_:]+(cook|level)' "$ENGINE"

# P. A recording of play is written by whatever keeps a history, so recording/ is
# below them all and names none: it knows core/ and the World they are in.
check_except "recording/ knows who writes into a recording" \
      '#[[:space:]]*include[[:space:]]*["<][^">]*/' \
      '["<](core|ecs|recording)/' \
      "$ENGINE/include/recording" "$ENGINE/src/recording"

exit $status
