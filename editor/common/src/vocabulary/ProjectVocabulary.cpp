#include "vocabulary/ProjectVocabulary.h"

const VocabularyCatalog& ProjectVocabulary::Names()
{
    if (Catalog == nullptr)
    {
        Catalog = std::make_unique<VocabularyCatalog>();
        if (Module)
            Module(*Catalog);
        Catalog->DeclareContent(Assets);
    }
    return *Catalog;
}

void ProjectVocabulary::Forget()
{
    Catalog.reset();
    ++Declared;
}
