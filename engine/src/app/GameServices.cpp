#include <app/GameServices.h>

#include <core/logging/Logger.h>

#include <string>

GameServices::GameServices(World& world, VerbDispatcher* verbs, AuthoredQueryDispatcher* queries, Logger& log)
    : Entities(world)
    , Verbs(verbs)
    , Queries(queries)
    , Log(log)
{
}

GameServices::~GameServices()
{
    Close();
    while (!Records.empty())
        Records.pop_back();
}

void GameServices::Keep(Record record)
{
    assert(!Closed && "a service was added after the game shut down");
    for (const std::string& name : record.Bindings.Unbound())
        Log.Error("'{}' has an implementation but could not be bound: is its header in the module's API_HEADERS?",
                  name);
    Records.push_back(std::move(record));
}

void GameServices::Close()
{
    if (std::exchange(Closed, true))
        return;
    for (auto record = Records.rbegin(); record != Records.rend(); ++record)
    {
        record->Bindings.Reset();
        if (record->Close != nullptr)
            record->Close(record->Service.get());
    }
}
