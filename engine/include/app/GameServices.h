#pragma once

#include <authored/AuthoredApi.h>

#include <cassert>
#include <memory>
#include <typeindex>
#include <utility>
#include <vector>

class AuthoredQueryDispatcher;
class Logger;
class VerbDispatcher;
class World;

//=============================================================================
// GameServices
//
// The objects a game keeps for a run that are not systems: what its systems
// share, and what implements its verbs and queries. Reached through
// Engine::Services from OnStart onwards.
//
//   WeaponModes& modes = engine.Services().Add<WeaponModes>(world, assets);
//
// Add constructs the service, binds every verb and query its header annotates,
// and logs any that did not bind. Nothing has to be undone by hand: after
// OnShutdown the engine closes the game's systems and then the services, each
// last added first. Closing one unbinds it, then calls its Close if it has one.
// A closed service stays in memory until the schedule is gone, because the
// level's last detaches still reach the systems that point at it.
//=============================================================================
class GameServices
{
public:
    GameServices(World& world, VerbDispatcher* verbs, AuthoredQueryDispatcher* queries, Logger& log);
    ~GameServices();

    GameServices(const GameServices&) = delete;
    GameServices& operator=(const GameServices&) = delete;

    template<typename T, typename... Args>
    T& Add(Args&&... args);

    // The queries a component's own SENCHA_QUERY fields answer.
    template<HasAuthoredFieldQueries T>
    void AddQueriesOf();

    // Null when the game added none.
    template<typename T>
    [[nodiscard]] T* Get() const;

    void Close();

private:
    struct Record
    {
        std::type_index Type;
        std::shared_ptr<void> Service;
        AuthoredApiBindings Bindings;
        void (*Close)(void*) = nullptr;
    };

    void Keep(Record record);

    World& Entities;
    VerbDispatcher* Verbs;
    AuthoredQueryDispatcher* Queries;
    Logger& Log;
    std::vector<Record> Records;
    bool Closed = false;
};

template<typename T, typename... Args>
T& GameServices::Add(Args&&... args)
{
    assert(Get<T>() == nullptr && "this service was already added");
    auto service = std::make_shared<T>(std::forward<Args>(args)...);
    T& added = *service;
    Record record{ .Type = typeid(T), .Service = std::move(service), .Bindings = {} };
    if constexpr (HasAuthoredVerbs<T> || HasAuthoredQueries<T>)
        record.Bindings = BindAuthoredApi(Verbs, Queries, added);
    if constexpr (requires { added.Close(); })
        record.Close = [](void* closing) { static_cast<T*>(closing)->Close(); };
    Keep(std::move(record));
    return added;
}

template<HasAuthoredFieldQueries T>
void GameServices::AddQueriesOf()
{
    if (Queries != nullptr)
        Keep({ .Type = typeid(T), .Service = nullptr, .Bindings = BindAuthoredApi<T>(*Queries, Entities) });
}

template<typename T>
T* GameServices::Get() const
{
    for (const Record& record : Records)
        if (record.Type == typeid(T))
            return static_cast<T*>(record.Service.get());
    return nullptr;
}
