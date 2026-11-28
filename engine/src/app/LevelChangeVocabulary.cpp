#include <app/LevelChangeVocabulary.h>

#include <app/LevelChange.h>

#include <string>
#include <utility>

VerbRefusal<LevelChangeAdmission> LevelChangeOperations::Change(std::string_view level, LevelMemory memory,
                                                                LevelChangeBodies bodies, LevelKind kind,
                                                                std::string_view arrival)
{
    if (level.empty())
        return VerbArgumentAnswer(VerbAdmission::InvalidArguments, 0);
    LevelChangeRequest request =
        LevelChangeRequest::Travel(LevelReference{ .Kind = kind, .Name = std::string(level) }, memory, bodies);
    request.At(std::string(arrival));
    return Changes->Request(std::move(request));
}
