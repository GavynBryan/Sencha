#pragma once

#include "data/DataDocumentStore.h"
#include "documents/DocumentSourceSet.h"
#include "project/ProjectContentMount.h"
#include "project/ProjectFileSteps.h"
#include "vocabulary/ProjectVocabulary.h"
#include "vocabulary/TagDeclarations.h"

#include <assets/cook/ContentImporters.h>
#include <assets/runtime/RuntimeAssets.h>
#include <core/logging/LoggingProvider.h>

#include <filesystem>

// What declares a project's gameplay tags, as a Kyusu session holds it: a file made or trashed is mounted at once.
struct ProjectTags
{
    ProjectTags(RuntimeAssets& assets, LoggingProvider& logging, DocumentSourceSet& journal, DataDocumentStore& store,
                const std::filesystem::path& root)
        : Vocabulary(assets, {})
        , Steps({ root }, journal,
                { .IsAsset = {},
                  .Changed =
                      [this, &assets, &logging](const ProjectFileChange& change) {
                          MountProjectFileChange(change, assets, Importers.Registry(), logging);
                          Vocabulary.Forget();
                      } })
        , Declarations(Vocabulary, store, &Steps)
        , Store(store)
    {
        Store.SetTags(&Declarations);
    }
    ~ProjectTags() { Store.SetTags(nullptr); }
    ProjectTags(const ProjectTags&) = delete;
    ProjectTags& operator=(const ProjectTags&) = delete;

    ContentImporterSet Importers;
    ProjectVocabulary Vocabulary;
    ProjectFileSteps Steps;
    TagDeclarations Declarations;

private:
    DataDocumentStore& Store;
};
