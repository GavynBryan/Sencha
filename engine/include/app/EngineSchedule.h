#pragma once

#include <app/GameContexts.h>

#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <queue>
#include <string>
#include <typeindex>
#include <unordered_map>
#include <utility>
#include <vector>

template<typename T>
concept HasScheduleInit = requires(T& t) { t.Init(); };

// Gives back what it holds in the engine, while all of it still exists. Called once,
// after the game's OnShutdown; the system itself lives until the schedule shuts down.
template<typename T>
concept HasClose = requires(T& t) { t.Close(); };

template<typename T>
concept HasScheduleShutdown = requires(T& t) { t.Shutdown(); };

template<typename T>
concept HasZoneResidency =
    requires(T& t, ZoneResidencyContext& ctx) { t.ZoneResidency(ctx); };

template<typename T>
concept HasPreSimulate =
    requires(T& t, PreSimulateContext& ctx) { t.PreSimulate(ctx); };

template<typename T>
concept HasFixedLogic = requires(T& t, FixedLogicContext& ctx) { t.FixedLogic(ctx); };

template<typename T>
concept HasPhysics = requires(T& t, PhysicsContext& ctx) { t.Physics(ctx); };

template<typename T>
concept HasPostFixed = requires(T& t, PostFixedContext& ctx) { t.PostFixed(ctx); };

template<typename T>
concept HasFrameUpdate = requires(T& t, FrameUpdateContext& ctx) { t.FrameUpdate(ctx); };

template<typename T>
concept HasPresentationUpdate =
    requires(T& t, PresentationUpdateContext& ctx) { t.PresentationUpdate(ctx); };

template<typename T>
concept HasExtractRender = requires(T& t, RenderExtractContext& ctx) { t.ExtractRender(ctx); };

template<typename T>
concept HasAudio = requires(T& t, AudioContext& ctx) { t.Audio(ctx); };

template<typename T>
concept HasEndFrame = requires(T& t, EndFrameContext& ctx) { t.EndFrame(ctx); };

template<typename T>
concept IsScheduledSystem =
    HasZoneResidency<T> || HasPreSimulate<T> || HasFixedLogic<T> || HasPhysics<T>
    || HasPostFixed<T> || HasFrameUpdate<T> || HasPresentationUpdate<T> || HasExtractRender<T>
    || HasAudio<T>
    || HasEndFrame<T>;

class SystemOrder;

// Declares its own place among the other systems, in its own .cpp. See SystemOrder.
template<typename T>
concept HasSystemOrder = requires(SystemOrder& order) { T::Order(order); };

// What one system has cost in one phase since timing was last reset.
struct ScheduleSystemTiming
{
    // The system's type_info name.
    const char* System = nullptr;
    const char* Phase = nullptr;
    std::uint64_t Calls = 0;
    std::uint64_t Nanoseconds = 0;
    std::uint64_t WorstNanoseconds = 0;
};

//=============================================================================
// EngineSchedule
//
// Registers game systems and dispatches their frame phase callbacks in order.
// Tracks lifecycle hooks, dependencies, and per-phase dispatch lists.
//=============================================================================
class EngineSchedule
{
public:
    EngineSchedule() = default;
    ~EngineSchedule() { Shutdown(); }

    EngineSchedule(const EngineSchedule&) = delete;
    EngineSchedule& operator=(const EngineSchedule&) = delete;
    EngineSchedule(EngineSchedule&&) = delete;
    EngineSchedule& operator=(EngineSchedule&&) = delete;

    template<typename T, typename... Args>
    T& Register(Args&&... args);

    template<typename T, typename TDep>
    void After();

    // T's place among the others, for an order declared outside T.
    template<typename T>
    [[nodiscard]] SystemOrder OrderOf();

    template<typename T>
    T* Get() const;

    template<typename T>
    bool Has() const;

    // Applies every system's own Order, sorts, then calls each Init.
    void Init();
    // Closes every system that can be, last registered first.
    void Close();
    void Shutdown();

    void RunZoneResidency(ZoneResidencyContext& ctx);
    void RunPreSimulate(PreSimulateContext& ctx);
    void RunFixedLogic(FixedLogicContext& ctx);
    void RunPhysics(PhysicsContext& ctx);
    void RunPostFixed(PostFixedContext& ctx);
    void RunFrameUpdate(FrameUpdateContext& ctx);
    void RunPresentationUpdate(PresentationUpdateContext& ctx);
    void RunExtractRender(RenderExtractContext& ctx);
    void RunAudio(AudioContext& ctx);
    void RunEndFrame(EndFrameContext& ctx);

    // Off by default; a measuring host turns it on, at one clock read per system call.
    void SetTimingEnabled(bool enabled) { TimingEnabled = enabled; }
    void ResetTimings();
    [[nodiscard]] std::vector<ScheduleSystemTiming> CollectTimings() const;
    [[nodiscard]] bool IsTimingEnabled() const { return TimingEnabled; }
    // Host work outside any system, such as render extraction and submission.
    void RecordFrameWork(const char* name, std::uint64_t nanoseconds);

private:
    friend class SystemOrder;

    // `system` runs after `dependency` in every frame phase they share.
    void AddOrder(std::type_index system, std::type_index dependency);

    // Fatal in every build: a dropped ordering shows up as wrong behaviour far
    // from here, and a cycle would remove whole systems from their phase.
    [[noreturn]] static void DieOfBadOrdering(const std::string& message)
    {
        std::fprintf(stderr, "EngineSchedule: %s\n", message.c_str());
        std::abort();
    }

    template<typename TContext>
    struct DispatchEntry
    {
        std::type_index TypeId;
        void* Ptr = nullptr;
        void (*Fn)(void*, TContext&) = nullptr;
        std::vector<std::type_index> DependsOn;
        std::uint64_t Calls = 0;
        std::uint64_t Nanoseconds = 0;
        std::uint64_t WorstNanoseconds = 0;
    };

    struct SystemRecord
    {
        std::type_index TypeId{ typeid(void) };
        void* Ptr = nullptr;
        void (*DeleteFn)(void*) = nullptr;
        void (*OrderFn)(EngineSchedule&) = nullptr;
        void (*InitFn)(void*) = nullptr;
        void (*CloseFn)(void*) = nullptr;
        void (*ShutdownFn)(void*) = nullptr;
    };

    template<typename T>
    static SystemRecord RecordOf(T* system);

    template<typename TContext>
    void Run(std::vector<DispatchEntry<TContext>>& entries, TContext& ctx);

    template<typename TContext>
    static void TopoSort(std::vector<DispatchEntry<TContext>>& entries);

    template<typename TContext>
    // False when this phase list has no entry for `tid`, so After can tell a
    // real ordering from one that landed nowhere.
    static bool AddDependency(std::vector<DispatchEntry<TContext>>& entries,
                              std::type_index tid,
                              std::type_index dep);

    std::vector<SystemRecord> Records;
    std::unordered_map<std::type_index, void*> TypeIndex;

    std::vector<DispatchEntry<ZoneResidencyContext>> ZoneResidencyEntries;
    std::vector<DispatchEntry<PreSimulateContext>> PreSimulateEntries;
    std::vector<DispatchEntry<FixedLogicContext>> FixedLogicEntries;
    std::vector<DispatchEntry<PhysicsContext>> PhysicsEntries;
    std::vector<DispatchEntry<PostFixedContext>> PostFixedEntries;
    std::vector<DispatchEntry<FrameUpdateContext>> FrameUpdateEntries;
    std::vector<DispatchEntry<PresentationUpdateContext>> PresentationUpdateEntries;
    std::vector<DispatchEntry<RenderExtractContext>> ExtractRenderEntries;
    std::vector<DispatchEntry<AudioContext>> AudioEntries;
    std::vector<DispatchEntry<EndFrameContext>> EndFrameEntries;

    bool Initialized = false;
    bool TimingEnabled = false;
    std::vector<ScheduleSystemTiming> FrameWork;
};

//=============================================================================
// SystemOrder
//
// A system says where it runs, beside its own code:
//
//   void SteeringSystem::Order(SystemOrder& order)   // static in the header
//   {
//       order.After<LookIntegrationSystem>();
//       order.Before<AbilitySystem, LocomotionSystem>();
//   }
//
// EngineSchedule::Init applies it once every system is registered, so nothing
// depends on the order of registration. Naming a system this schedule does not
// have stops the process; the IfPresent forms skip it, for a system some hosts
// leave out.
//=============================================================================
class SystemOrder
{
public:
    SystemOrder(EngineSchedule& schedule, std::type_index self)
        : Schedule(schedule)
        , Self(self)
    {
    }

    template<typename... TOther>
    void After()
    {
        (Schedule.AddOrder(Self, typeid(TOther)), ...);
    }

    template<typename... TOther>
    void Before()
    {
        (Schedule.AddOrder(typeid(TOther), Self), ...);
    }

    template<typename... TOther>
    void AfterIfPresent()
    {
        ((Schedule.Has<TOther>() ? After<TOther>() : void()), ...);
    }

    template<typename... TOther>
    void BeforeIfPresent()
    {
        ((Schedule.Has<TOther>() ? Before<TOther>() : void()), ...);
    }

private:
    EngineSchedule& Schedule;
    std::type_index Self;
};

// Times one span of host work when the schedule is timing; a clock read per span.
class ScheduleFrameWorkScope
{
public:
    ScheduleFrameWorkScope(EngineSchedule& schedule, const char* name)
        : Schedule(schedule.IsTimingEnabled() ? &schedule : nullptr)
        , Name(name)
    {
        if (Schedule != nullptr)
            Start = std::chrono::steady_clock::now();
    }

    ~ScheduleFrameWorkScope()
    {
        if (Schedule != nullptr)
            Schedule->RecordFrameWork(Name, static_cast<std::uint64_t>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - Start).count()));
    }

    ScheduleFrameWorkScope(const ScheduleFrameWorkScope&) = delete;
    ScheduleFrameWorkScope& operator=(const ScheduleFrameWorkScope&) = delete;

private:
    EngineSchedule* Schedule;
    const char* Name;
    std::chrono::steady_clock::time_point Start;
};

template<typename T>
EngineSchedule::SystemRecord EngineSchedule::RecordOf(T* system)
{
    SystemRecord rec;
    rec.TypeId = std::type_index(typeid(T));
    rec.Ptr = static_cast<void*>(system);
    rec.DeleteFn = [](void* p) { delete static_cast<T*>(p); };
    if constexpr (HasSystemOrder<T>)
        rec.OrderFn = [](EngineSchedule& schedule) {
            SystemOrder order = schedule.OrderOf<T>();
            T::Order(order);
        };
    if constexpr (HasClose<T>)
        rec.CloseFn = [](void* p) { static_cast<T*>(p)->Close(); };
    if constexpr (HasScheduleInit<T>)
        rec.InitFn = [](void* p) { static_cast<T*>(p)->Init(); };
    if constexpr (HasScheduleShutdown<T>)
        rec.ShutdownFn = [](void* p) { static_cast<T*>(p)->Shutdown(); };
    return rec;
}

template<typename T, typename... Args>
T& EngineSchedule::Register(Args&&... args)
{
    static_assert(IsScheduledSystem<T>,
        "T must implement at least one EngineSchedule phase method");

    assert(!Initialized && "Cannot register systems after EngineSchedule::Init()");
    assert(TypeIndex.find(std::type_index(typeid(T))) == TypeIndex.end()
        && "System type already registered");

    T* raw = new T(std::forward<Args>(args)...);
    TypeIndex.emplace(std::type_index(typeid(T)), static_cast<void*>(raw));

    Records.push_back(RecordOf(raw));

    if constexpr (HasZoneResidency<T>)
        ZoneResidencyEntries.push_back({ std::type_index(typeid(T)), raw,
            [](void* p, ZoneResidencyContext& ctx) { static_cast<T*>(p)->ZoneResidency(ctx); }, {} });
    if constexpr (HasPreSimulate<T>)
        PreSimulateEntries.push_back({ std::type_index(typeid(T)), raw,
            [](void* p, PreSimulateContext& ctx) { static_cast<T*>(p)->PreSimulate(ctx); }, {} });
    if constexpr (HasFixedLogic<T>)
        FixedLogicEntries.push_back({ std::type_index(typeid(T)), raw,
            [](void* p, FixedLogicContext& ctx) { static_cast<T*>(p)->FixedLogic(ctx); }, {} });
    if constexpr (HasPhysics<T>)
        PhysicsEntries.push_back({ std::type_index(typeid(T)), raw,
            [](void* p, PhysicsContext& ctx) { static_cast<T*>(p)->Physics(ctx); }, {} });
    if constexpr (HasPostFixed<T>)
        PostFixedEntries.push_back({ std::type_index(typeid(T)), raw,
            [](void* p, PostFixedContext& ctx) { static_cast<T*>(p)->PostFixed(ctx); }, {} });
    if constexpr (HasFrameUpdate<T>)
        FrameUpdateEntries.push_back({ std::type_index(typeid(T)), raw,
            [](void* p, FrameUpdateContext& ctx) { static_cast<T*>(p)->FrameUpdate(ctx); }, {} });
    if constexpr (HasPresentationUpdate<T>)
        PresentationUpdateEntries.push_back({ std::type_index(typeid(T)), raw,
            [](void* p, PresentationUpdateContext& ctx) { static_cast<T*>(p)->PresentationUpdate(ctx); }, {} });
    if constexpr (HasExtractRender<T>)
        ExtractRenderEntries.push_back({ std::type_index(typeid(T)), raw,
            [](void* p, RenderExtractContext& ctx) { static_cast<T*>(p)->ExtractRender(ctx); }, {} });
    if constexpr (HasAudio<T>)
        AudioEntries.push_back({ std::type_index(typeid(T)), raw,
            [](void* p, AudioContext& ctx) { static_cast<T*>(p)->Audio(ctx); }, {} });
    if constexpr (HasEndFrame<T>)
        EndFrameEntries.push_back({ std::type_index(typeid(T)), raw,
            [](void* p, EndFrameContext& ctx) { static_cast<T*>(p)->EndFrame(ctx); }, {} });

    return *raw;
}

template<typename T, typename TDep>
void EngineSchedule::After()
{
    AddOrder(typeid(T), typeid(TDep));
}

template<typename T>
SystemOrder EngineSchedule::OrderOf()
{
    return SystemOrder(*this, typeid(T));
}

template<typename T>
T* EngineSchedule::Get() const
{
    auto it = TypeIndex.find(std::type_index(typeid(T)));
    return it != TypeIndex.end() ? static_cast<T*>(it->second) : nullptr;
}

template<typename T>
bool EngineSchedule::Has() const
{
    return TypeIndex.find(std::type_index(typeid(T))) != TypeIndex.end();
}

template<typename TContext>
void EngineSchedule::Run(std::vector<DispatchEntry<TContext>>& entries, TContext& ctx)
{
    if (!TimingEnabled)
    {
        for (const auto& entry : entries)
            entry.Fn(entry.Ptr, ctx);
        return;
    }
    using Clock = std::chrono::steady_clock;
    for (auto& entry : entries)
    {
        const Clock::time_point start = Clock::now();
        entry.Fn(entry.Ptr, ctx);
        const auto spent = static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count());
        ++entry.Calls;
        entry.Nanoseconds += spent;
        entry.WorstNanoseconds = entry.WorstNanoseconds < spent ? spent : entry.WorstNanoseconds;
    }
}

template<typename TContext>
bool EngineSchedule::AddDependency(std::vector<DispatchEntry<TContext>>& entries,
                                   std::type_index tid,
                                   std::type_index dep)
{
    // Both ends, in this list. A dependency naming a type the list does not
    // contain is one the sort has nothing to order against and drops, so
    // recording it would be the silent no-op this returns false to report --
    // and the two ends being in different phases is exactly how that happens.
    DispatchEntry<TContext>* subject = nullptr;
    bool hasDependency = false;
    for (auto& entry : entries)
    {
        if (entry.TypeId == tid)
            subject = &entry;
        if (entry.TypeId == dep)
            hasDependency = true;
    }
    if (subject == nullptr || !hasDependency)
        return false;

    subject->DependsOn.push_back(dep);
    return true;
}

template<typename TContext>
void EngineSchedule::TopoSort(std::vector<DispatchEntry<TContext>>& entries)
{
    if (entries.size() <= 1)
        return;

    std::unordered_map<std::type_index, size_t> idx;
    idx.reserve(entries.size());
    for (size_t i = 0; i < entries.size(); ++i)
        idx.emplace(entries[i].TypeId, i);

    std::vector<int> inDegree(entries.size(), 0);
    std::vector<std::vector<size_t>> adj(entries.size());

    for (size_t i = 0; i < entries.size(); ++i)
    {
        for (const auto& dep : entries[i].DependsOn)
        {
            auto it = idx.find(dep);
            if (it == idx.end())
                continue;
            const size_t j = it->second;
            adj[j].push_back(i);
            ++inDegree[i];
        }
    }

    std::queue<size_t> q;
    for (size_t i = 0; i < entries.size(); ++i)
        if (inDegree[i] == 0)
            q.push(i);

    std::vector<DispatchEntry<TContext>> sorted;
    sorted.reserve(entries.size());
    while (!q.empty())
    {
        const size_t n = q.front();
        q.pop();
        sorted.push_back(std::move(entries[n]));
        for (size_t m : adj[n])
            if (--inDegree[m] == 0)
                q.push(m);
    }

    if (sorted.size() != entries.size())
        DieOfBadOrdering("a cycle in EngineSchedule dependency declarations would drop systems from their phase");

    entries = std::move(sorted);
}
