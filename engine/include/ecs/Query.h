#pragma once

#include <ecs/ArchetypeSignature.h>
#include <ecs/Chunk.h>
#include <ecs/ComponentId.h>
#include <ecs/QueryAccessors.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>

#include <array>
#include <cassert>
#include <cstdint>
#include <span>
#include <type_traits>
#include <utility>
#include <vector>

template <typename A, typename... Ts>
struct AccessorIndexOf;

template <typename A>
struct AccessorIndexOf<A> : std::integral_constant<size_t, 0> {};

template <typename A, typename Head, typename... Tail>
struct AccessorIndexOf<A, Head, Tail...>
    : std::integral_constant<size_t,
          std::is_same_v<A, Head>
              ? 0
              : 1 + AccessorIndexOf<A, Tail...>::value>
{};

namespace QueryDetail
{
    template <typename T, typename... Ts>
    constexpr size_t TypeCount = (size_t{ 0 } + ... + (std::is_same_v<T, Ts> ? 1u : 0u));

    template <typename... Accessors>
    constexpr bool HasUniqueAccessors = ((TypeCount<Accessors, Accessors...> == 1) && ...);

    template <typename A>
    constexpr bool AccessorTargetsColumnType =
        !(IsRead<A>::value || IsWrite<A>::value || IsChanged<A>::value)
        || !std::is_empty_v<typename A::Component>;

    template <typename T, typename... Accessors>
    constexpr bool ConflictsWithOthers =
        (IsRead<T>::value && (TypeCount<Write<typename T::Component>, Accessors...> > 0))
        || (IsWithout<T>::value && (
            TypeCount<Read<typename T::Component>, Accessors...> > 0
            || TypeCount<Write<typename T::Component>, Accessors...> > 0
            || TypeCount<With<typename T::Component>, Accessors...> > 0
            || TypeCount<Changed<typename T::Component>, Accessors...> > 0));
} // namespace QueryDetail

template <typename... Accessors>
struct ChunkView
{
    static constexpr size_t NAcc = sizeof...(Accessors);

    Chunk*                     RawChunk = nullptr;
    const World*               Owner    = nullptr;
    uint32_t                   Frame    = 0;
    std::array<uint32_t, NAcc> ColIndices{};

    const EntityIndex* Entities() const { return RawChunk->EntityIndices(); }

    EntityId Entity(uint32_t row) const
    {
        assert(Owner != nullptr && row < Count());
        return Owner->ResolveEntityIndex(Entities()[row]);
    }

    uint32_t           Count()     const { return RawChunk->RowCount; }
    StoragePartitionId Partition() const { return RawChunk->Partition; }

    template <typename T>
    std::span<const T> Read() const
    {
        constexpr size_t I = AccessorIndexOf<::Read<T>, Accessors...>::value;
        static_assert(I < NAcc, "Read<T> not in query accessor list");
        const uint32_t col = ColIndices[I];
        assert(col != UINT32_MAX && "Read<T>: column not found in chunk");
        return RawChunk->ColumnSpan<const T>(col);
    }

    // Optional read-only column lookup without filtering the query on T.
    template <typename T>
    std::span<const T> TryRead() const
    {
        static_assert(!std::is_empty_v<T>, "TryRead requires a non-tag component");
        const ComponentId id = Owner->GetComponentIdByType(ResolveComponentTypeId<T>());
        if (id == InvalidComponentId)
            return {};
        const uint32_t col = RawChunk->FindColumn(id);
        return col == UINT32_MAX ? std::span<const T>{} : RawChunk->ColumnSpan<const T>(col);
    }

    template <typename T>
    std::span<T> Write()
    {
        constexpr size_t I = AccessorIndexOf<::Write<T>, Accessors...>::value;
        static_assert(I < NAcc, "Write<T> not in query accessor list");
        const uint32_t col = ColIndices[I];
        assert(col != UINT32_MAX && "Write<T>: column not found in chunk");
        return RawChunk->ColumnSpan<T>(col);
    }
};

// Cached archetype query; Write<T> queries require mutable World& and bump versions conservatively.
template <typename... Accessors>
class Query
{
    static_assert((IsQueryAccessor<Accessors> && ...),
                  "Query parameters must be Read<T>, Write<T>, With<T>, Without<T>, or Changed<T>.");
    static_assert((QueryDetail::AccessorTargetsColumnType<Accessors> && ...),
                  "Read<T>, Write<T>, and Changed<T> cannot be used with empty tag components; use With<T>.");
    static_assert(QueryDetail::HasUniqueAccessors<Accessors...>,
                  "Duplicate accessor in Query parameter list.");
    static_assert((!QueryDetail::ConflictsWithOthers<Accessors, Accessors...> && ...),
                  "Conflicting accessors in Query parameter list (e.g. Read+Write or With+Without).");

public:
    static constexpr size_t NAcc = sizeof...(Accessors);
    static constexpr bool   IsReadOnly = (!IsWrite<Accessors>::value && ...);

    explicit Query(World& world) : W(&world)
    {
        BuildSignatures(std::index_sequence_for<Accessors...>{});
        RebuildMatchingArchetypes();
    }

    explicit Query(const World& world)
        requires IsReadOnly
        : W(&world)
    {
        BuildSignatures(std::index_sequence_for<Accessors...>{});
        RebuildMatchingArchetypes();
    }

    template <typename F>
    void ForEachChunk(F&& fn, uint32_t referenceFrame = 0)
    {
        ForEachChunkImpl<false>(nullptr, std::forward<F>(fn), referenceFrame);
    }

    template <typename F>
    void ForEachChunkIn(
        const StoragePartitionSet& partitions,
        F&& fn,
        uint32_t referenceFrame = 0)
    {
        ForEachChunkImpl<true>(&partitions, std::forward<F>(fn), referenceFrame);
    }

    // The whole World when `partitions` is null, for a system also run outside a schedule.
    template <typename F>
    void ForEachChunkIn(const StoragePartitionSet* partitions, F&& fn, uint32_t referenceFrame = 0)
    {
        if (partitions != nullptr)
            ForEachChunkIn(*partitions, std::forward<F>(fn), referenceFrame);
        else
            ForEachChunk(std::forward<F>(fn), referenceFrame);
    }

    void RebuildMatchingArchetypes()
    {
        MatchingArchetypes.clear();
        const auto& archetypes = W->GetArchetypes();
        for (uint32_t i = 0; i < static_cast<uint32_t>(archetypes.size()); ++i)
        {
            if (SignatureMatches(archetypes[i]->Signature, RequiredSig, ExcludedSig))
                MatchingArchetypes.push_back(i);
        }
        CachedArchetypeCount = static_cast<uint32_t>(archetypes.size());
    }

private:
    const World* W;

    ArchetypeSignature RequiredSig;
    ArchetypeSignature ExcludedSig;
    ArchetypeSignature ChangedSig;

    std::array<ComponentId, NAcc> CachedIds{};
    std::vector<uint32_t>         MatchingArchetypes;
    uint32_t                      CachedArchetypeCount = 0;

    template <bool FilterByPartition, typename F>
    void ForEachChunkImpl(
        const StoragePartitionSet* partitions,
        F&& fn,
        uint32_t referenceFrame)
    {
        assert((referenceFrame == 0 || ChangedSig.any())
               && "referenceFrame passed to a query with no Changed<T> accessor.");
        if constexpr (FilterByPartition)
            assert(partitions != nullptr);

        const World::QueryScope queryScope(*W);
        RebuildIfStale();

        const uint32_t frame = W->CurrentFrame();

        for (uint32_t archIdx : MatchingArchetypes)
        {
            Archetype& arch = *W->GetArchetypes()[archIdx];
            if (arch.Chunks.empty())
                continue;

            ChunkView<Accessors...> view;
            view.Owner = W;
            view.Frame = frame;
            PopulateColIndices(view, *arch.Chunks[0], std::index_sequence_for<Accessors...>{});

            for (auto& chunkPtr : arch.Chunks)
            {
                Chunk& chunk = *chunkPtr;
                if (chunk.IsEmpty())
                    continue;
                if constexpr (FilterByPartition)
                {
                    if (!partitions->Contains(chunk.Partition))
                        continue;
                }
                if (!PassesChangedFilter(chunk, referenceFrame))
                    continue;

                view.RawChunk = &chunk;
                {
                    const ScopedWritePublish publish{ *this, chunk, view, frame };
                    fn(view);
                }
            }
        }
    }

    struct ScopedWritePublish
    {
        ~ScopedWritePublish()
        {
            Q.BumpWriteVersions(C, V, Frame, std::index_sequence_for<Accessors...>{});
        }

        Query&                         Q;
        Chunk&                         C;
        const ChunkView<Accessors...>& V;
        uint32_t                       Frame;
    };

    template <size_t... Is>
    void BuildSignatures(std::index_sequence<Is...>)
    {
        RequiredSig.reset();
        ExcludedSig.reset();
        ChangedSig.reset();
        (AddAccessorToSigs<Is, Accessors>(), ...);
    }

    template <size_t I, typename A>
    void AddAccessorToSigs()
    {
        const ComponentId id = W->template GetComponentId<typename A::Component>();
        CachedIds[I] = id;
        if constexpr (IsRead<A>::value || IsWrite<A>::value || IsWith<A>::value)
        {
            RequiredSig.set(id);
        }
        else if constexpr (IsChanged<A>::value)
        {
            RequiredSig.set(id);
            ChangedSig.set(id);
        }
        else if constexpr (IsWithout<A>::value)
        {
            ExcludedSig.set(id);
        }
    }

    bool PassesChangedFilter(const Chunk& chunk, uint32_t referenceFrame) const
    {
        if (ChangedSig.none())
            return true;
        for (uint32_t c = 0; c < chunk.ColumnCount; ++c)
        {
            if (!ChangedSig.test(chunk.Columns[c].Id))
                continue;
            if (chunk.ColumnLastWrittenFrame(c) <= referenceFrame)
                return false;
        }
        return true;
    }

    template <size_t... Is>
    void PopulateColIndices(ChunkView<Accessors...>& view,
                            const Chunk& chunk,
                            std::index_sequence<Is...>)
    {
        (PopulateOne<Is, Accessors>(view, chunk), ...);
    }

    template <size_t I, typename A>
    void PopulateOne(ChunkView<Accessors...>& view, const Chunk& chunk)
    {
        if constexpr (IsRead<A>::value || IsWrite<A>::value)
            view.ColIndices[I] = chunk.FindColumn(CachedIds[I]);
        else
            view.ColIndices[I] = UINT32_MAX;
    }

    void RebuildIfStale()
    {
        if (W->GetArchetypes().size() != CachedArchetypeCount)
            RebuildMatchingArchetypes();
    }

    template <size_t... Is>
    void BumpWriteVersions(
        Chunk& chunk,
        const ChunkView<Accessors...>& view,
        uint32_t frame,
        std::index_sequence<Is...>)
    {
        (BumpOneWrite<Is, Accessors>(chunk, view, frame), ...);
    }

    template <size_t I, typename A>
    void BumpOneWrite(Chunk& chunk, const ChunkView<Accessors...>& view, uint32_t frame)
    {
        if constexpr (IsWrite<A>::value)
        {
            const uint32_t col = view.ColIndices[I];
            assert(col != UINT32_MAX);
            chunk.BumpColumnVersion(col, frame);
        }
    }
};
