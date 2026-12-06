#pragma once

// Component/field annotations read by sencha-component-codegen (empty in normal builds).
#if defined(SENCHA_CODEGEN)
#  define SENCHA_ANNOTATE(text) __attribute__((annotate(text)))
#else
#  define SENCHA_ANNOTATE(text)
#endif

#define SENCHA_COMPONENT(identity)    SENCHA_ANNOTATE("sencha.identity=" identity)
#define SENCHA_SCHEMA(name)           SENCHA_ANNOTATE("sencha.schema=" name)
#define SENCHA_SCENE_CHUNK(fourcc)    SENCHA_ANNOTATE("sencha.scene_chunk=" fourcc)
#define SENCHA_REPLICATED             SENCHA_ANNOTATE("sencha.replicated")
#define SENCHA_PREDICTED              SENCHA_ANNOTATE("sencha.predicted")
#define SENCHA_AUTHORITY_MATERIALIZED SENCHA_ANNOTATE("sencha.authority_materialized")
#define SENCHA_NON_REMOVABLE          SENCHA_ANNOTATE("sencha.non_removable")
#define SENCHA_SAVED                  SENCHA_ANNOTATE("sencha.saved")
#define SENCHA_VISUAL_MESH(asset)     SENCHA_ANNOTATE("sencha.visual_mesh=" asset)
#define SENCHA_PLACEABLE(label)       SENCHA_ANNOTATE("sencha.placeable=" label)
#define SENCHA_PLACE_ICON(icon)       SENCHA_ANNOTATE("sencha.place_icon=" icon)

#define SENCHA_FIELD(name)            SENCHA_ANNOTATE("sencha.field=" name)
#define SENCHA_RUNTIME                SENCHA_ANNOTATE("sencha.runtime")
#define SENCHA_UNSAVED                SENCHA_ANNOTATE("sencha.unsaved")
#define SENCHA_OWNER_ONLY             SENCHA_ANNOTATE("sencha.owner_only")
#define SENCHA_OWNER_LOCAL            SENCHA_ANNOTATE("sencha.owner_local")
#define SENCHA_LOCAL_ONLY             SENCHA_ANNOTATE("sencha.local_only")
#define SENCHA_COLOR                  SENCHA_ANNOTATE("sencha.color")
#define SENCHA_DEGREES                SENCHA_ANNOTATE("sencha.degrees")
#define SENCHA_OPTIONAL               SENCHA_ANNOTATE("sencha.optional")

#define SENCHA_ASSET(kind)            SENCHA_ANNOTATE("sencha.asset=" #kind)
#define SENCHA_ASSET_LIST(kind)       SENCHA_ANNOTATE("sencha.asset_list=" #kind)
#define SENCHA_DATA_ASSET(subtype)    SENCHA_ANNOTATE("sencha.data_asset=" #subtype)

#define SENCHA_LABEL(text)            SENCHA_ANNOTATE("sencha.label=" text)
#define SENCHA_TOOLTIP(text)          SENCHA_ANNOTATE("sencha.tooltip=" text)

#define SENCHA_QUANTIZE(min, max, bits) \
    SENCHA_ANNOTATE("sencha.quantize=" #min "," #max "," #bits)
