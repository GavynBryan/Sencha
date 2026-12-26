#pragma once

#include <ecs/ComponentAnnotations.h>

// Annotations that expose C++ declarations to authored content. Read only by
// sencha-component-codegen; empty in a normal compile. Usage and rules:
// docs/gameplay/authored-api.md.

#define SENCHA_ANNOTATION_PICK(_1, _2, chosen, ...) chosen

// On a method.
#define SENCHA_VERB(identity)        SENCHA_ANNOTATE("sencha.verb=" identity)
#define SENCHA_QUERY(identity)       SENCHA_ANNOTATE("sencha.query=" identity)
#define SENCHA_LEASE(identity)       SENCHA_ANNOTATE("sencha.lease=" identity)
#define SENCHA_LEASE_RELEASE(identity) SENCHA_ANNOTATE("sencha.lease_release=" identity)
#define SENCHA_LEASE_STANDING(identity) SENCHA_ANNOTATE("sencha.lease_standing=" identity)
#define SENCHA_DESCRIPTION(text)     SENCHA_ANNOTATE("sencha.description=" text)
// How it reads with what it is given: SENCHA_PHRASE("Launch {target}[ at {speed}]"). Also on an event.
#define SENCHA_PHRASE(text)          SENCHA_ANNOTATE("sencha.phrase=" text)
#define SENCHA_CATEGORY(text)        SENCHA_ANNOTATE("sencha.category=" text)
#define SENCHA_COSMETIC              SENCHA_ANNOTATE("sencha.cosmetic")
// An AuthoredPrediction enumerator: SENCHA_PREDICTION(Simulation).
#define SENCHA_PREDICTION(prediction) SENCHA_ANNOTATE("sencha.prediction=" #prediction)
#define SENCHA_COMPLETES             SENCHA_ANNOTATE("sencha.completes")
// On a lease taking its VerbInvocation: changed arguments reach a hold as LeaseStep::Update.
#define SENCHA_UPDATES               SENCHA_ANNOTATE("sencha.updates")
#define SENCHA_REFUSES(commaSeparatedNames) SENCHA_ANNOTATE("sencha.refuses=" commaSeparatedNames)
#define SENCHA_RESULT_1(key)         SENCHA_ANNOTATE("sencha.result=" key)
#define SENCHA_RESULT_2(key, type)                                             \
    SENCHA_ANNOTATE("sencha.result=" key)                                      \
    SENCHA_ANNOTATE("sencha.result_component=" #type)
// SENCHA_RESULT(key) or SENCHA_RESULT(key, Component), on a verb returning VerbResult.
#define SENCHA_RESULT(...)                                                     \
    SENCHA_ANNOTATION_PICK(__VA_ARGS__, SENCHA_RESULT_2, SENCHA_RESULT_1, unused)(__VA_ARGS__)

// On a parameter. SENCHA_LABEL, SENCHA_DESCRIPTION, SENCHA_ASSET and
// SENCHA_DATA_ASSET apply here too.
#define SENCHA_ARG(key)              SENCHA_ANNOTATE("sencha.arg=" key)
#define SENCHA_RANGE(min, max)       SENCHA_ANNOTATE("sencha.range=" #min "," #max)
#define SENCHA_MIN(value)            SENCHA_ANNOTATE("sencha.min=" #value)
#define SENCHA_MAX(value)            SENCHA_ANNOTATE("sencha.max=" #value)
#define SENCHA_UNITS(text)           SENCHA_ANNOTATE("sencha.units=" text)
// The editor widget a parameter's row uses: SENCHA_WIDGET("direction").
#define SENCHA_WIDGET(name)          SENCHA_ANNOTATE("sencha.widget=" name)
// On an optional entity of a cosmetic verb: docs/gameplay/authored-api.md, "Left out for other machines".
#define SENCHA_OMIT_UNREPLICATED     SENCHA_ANNOTATE("sencha.omit_unreplicated")
// On a Vec3d the operation takes past a link's openings itself: docs/gameplay/authored-api.md, "A place somebody holds".
#define SENCHA_HELD_POINT            SENCHA_ANNOTATE("sencha.held_point")
#define SENCHA_TARGET_1(key)         SENCHA_ANNOTATE("sencha.target=" key)
#define SENCHA_TARGET_2(key, type)                                             \
    SENCHA_ANNOTATE("sencha.target=" key)                                      \
    SENCHA_ANNOTATE("sencha.target_component=" #type)
// SENCHA_TARGET(key) or SENCHA_TARGET(key, Component).
#define SENCHA_TARGET(...)                                                     \
    SENCHA_ANNOTATION_PICK(__VA_ARGS__, SENCHA_TARGET_2, SENCHA_TARGET_1, unused)(__VA_ARGS__)

// On a struct. SENCHA_QUERY also applies to component members.
#define SENCHA_EVENT(identity)       SENCHA_ANNOTATE("sencha.event=" identity)
#define SENCHA_EVENT_SOURCE(type)    SENCHA_ANNOTATE("sencha.event_source=" #type)
// The key of the entity field that is who is responsible: SENCHA_EVENT_INSTIGATOR("activator").
#define SENCHA_EVENT_INSTIGATOR(key) SENCHA_ANNOTATE("sencha.event_instigator=" key)
// The query that still answers for it once it is past: SENCHA_EVENT_ANSWERED_BY("sensor.occupants").
#define SENCHA_EVENT_ANSWERED_BY(query) SENCHA_ANNOTATE("sencha.event_answered_by=" query)
// A result of SENCHA_FIELD members, answered whole, or a record inside a data type.
#define SENCHA_RECORD                SENCHA_ANNOTATE("sencha.record")
// A structured-data asset type: SENCHA_DATA_TYPE("game.settings", 1). Takes
// SENCHA_LABEL and SENCHA_DESCRIPTION; its members are a record's.
#define SENCHA_DATA_TYPE(name, version)                                        \
    SENCHA_ANNOTATE("sencha.data_type=" name)                                  \
    SENCHA_ANNOTATE("sencha.data_version=" #version)

// On a member of a record or data type, beside SENCHA_FIELD. SENCHA_TOOLTIP,
// SENCHA_OPTIONAL, SENCHA_MIN, SENCHA_MAX, SENCHA_RANGE, SENCHA_UNITS,
// SENCHA_WIDGET, SENCHA_ASSET and SENCHA_DATA_ASSET apply here too.
#define SENCHA_GAMEPLAY_TAG          SENCHA_ANNOTATE("sencha.gameplay_tag")
// The key a list tells this record's elements apart by: no two may share one.
#define SENCHA_STABLE_KEY            SENCHA_ANNOTATE("sencha.stable_key")
// SENCHA_STABLE_KEY, for a key another list declares: a copy of the record keeps it.
#define SENCHA_DECLARED_KEY          SENCHA_ANNOTATE("sencha.declared_key")
// On a std::vector<AuthoredParameterValue>: the key of the SENCHA_DATA_ASSET member beside it
// whose asset declares what the list gives.
#define SENCHA_PARAMETERS_OF(key)    SENCHA_ANNOTATE("sencha.parameters_of=" key)
// On a list of records: the key of the member an editor titles each one by.
#define SENCHA_TITLED_BY(key)        SENCHA_ANNOTATE("sencha.titled_by=" key)
// How far one nudge of a number moves it in an editor.
#define SENCHA_STEP(value)           SENCHA_ANNOTATE("sencha.step=" #value)
// Instead of SENCHA_FIELD: a record member whose fields sit at this level.
#define SENCHA_INLINE                SENCHA_ANNOTATE("sencha.inline")
