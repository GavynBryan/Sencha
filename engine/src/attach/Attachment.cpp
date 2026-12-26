#include <attach/Attachment.h>

#include <anim/AnimPosePool.h>
#include <anim/AnimPoseState.h>
#include <anim/AnimRig.h>
#include <anim/AnimRigBinding.h>
#include <anim/SkeletonCache.h>
#include <anim/SkinningPalette.h>
#include <core/logging/Logger.h>
#include <ecs/Query.h>
#include <net/NetReplicationComponents.h>
#include <render/PresentedWith.h>
#include <render/extract/SkinnedMeshPose.h>
#include <render/StaticMeshComponent.h>
#include <world/transform/TransformComponents.h>
#include <world/transform/TransformHierarchy.h>
#include <world/transform/PresentationPose.h>
#include <world/transform/TransformHistory.h>

#include <algorithm>
#include <optional>
#include <vector>

namespace
{
    // What attachments keep beside the World: entities whose ending a hook could
    // only queue, the cached query the placement walks, and what it has said.
    struct AttachmentRuntime
    {
        Logger* Log = nullptr;
        std::vector<EntityId> PendingDestroy;
        const World* QueryWorld = nullptr;
        std::optional<Query<Write<LocalTransform>, Read<Attachment>>> Placed;
        std::vector<EntityId> Rebind;
        std::vector<EntityId> MayRemount;
        std::vector<Mat4> BindPose;
    };

    AttachmentRuntime* RuntimeOf(World& world) { return world.TryGetResource<AttachmentRuntime>(); }

    // A joint of `skeleton` in its root's model space as the root is drawn: posed
    // as its skin is at `alpha`, or at bind when unposed or posing another skeleton.
    Mat4 PresentedJointModel(const AnimPosePool::Slot* slot, SkeletonHandle handle, const SkeletonData& skeleton,
                             std::uint32_t joint, double alpha, std::vector<Mat4>& bindScratch)
    {
        if (MatchSkinnedPose(slot, handle, skeleton.Joints.size()) == SkinnedPoseMatch::Posed)
            return slot->PresentedModel(skeleton, static_cast<float>(alpha))[joint];
        BuildBindModelTransforms(skeleton, bindScratch);
        return bindScratch[joint];
    }

    const AnimBoundRig* BoundRigOf(World& world, EntityId root)
    {
        if (!world.IsRegistered<AnimRig>())
            return nullptr;
        const AnimRig* rig = world.TryGet<AnimRig>(root);
        AnimRigBindings* bindings = world.TryGetResource<AnimRigBindings>();
        return rig != nullptr && bindings != nullptr ? bindings->Resolve(rig->Rig, world) : nullptr;
    }

    EntityId StandInOf(const World& world, EntityId root)
    {
        const SocketStandIn* standIn = world.IsRegistered<SocketStandIn>() ? world.TryGet<SocketStandIn>(root) : nullptr;
        return standIn != nullptr && world.IsAlive(standIn->Entity) ? standIn->Entity : EntityId{};
    }

    // The entity whose rig answers for `root`'s socket.
    EntityId SocketBodyOf(World& world, EntityId root, std::string_view socket)
    {
        const EntityId standIn = StandInOf(world, root);
        const AnimBoundRig* rig = standIn.IsValid() ? BoundRigOf(world, standIn) : nullptr;
        return rig != nullptr && rig->FindSocket(socket).IsValid() ? standIn : root;
    }

    // Binds `fields` to its socket on `body`'s rig, or leaves them as they are.
    AttachResult BindSocket(World& world, EntityId body, Attachment& fields)
    {
        const AnimBoundRig* rig = BoundRigOf(world, body);
        if (rig == nullptr)
            return AttachResult::RootUnposable;
        const RigSocketIndex index = rig->FindSocket(fields.Socket.View());
        if (!index.IsValid())
            return AttachResult::SocketUnknown;
        const AnimBoundSocket& socket = rig->Sockets[index.Value];
        fields.SocketOffset = socket.Offset;
        fields.Skeleton = rig->Skeleton;
        fields.RigGeneration = rig->Generation;
        fields.Joint = socket.Joint;
        fields.Binding = AttachmentBinding::Joint;
        return AttachResult::Attached;
    }

    bool IsCosmetic(const World& world, EntityId entity)
    {
        const bool interpolated =
            world.IsRegistered<WorldTransformHistory>() && world.HasComponent<WorldTransformHistory>(entity);
        return !IsReplicated(world, entity) && !interpolated;
    }

    // The body an entity is worn by when it is itself an attachment, else itself.
    EntityId RootThrough(const World& world, EntityId mount)
    {
        const Attachment* attachment = world.TryGet<Attachment>(mount);
        return attachment != nullptr ? attachment->Root : mount;
    }

    // What an entity is drawn as part of, through everything it is mounted on.
    EntityId OutermostBody(const World& world, EntityId entity)
    {
        for (const Attachment* attachment = world.TryGet<Attachment>(entity); attachment != nullptr;
             attachment = world.TryGet<Attachment>(entity))
            entity = attachment->Mount;
        return entity;
    }

    void QueueMountedOn(World& world, EntityId root, EntityId mount, std::vector<EntityId>& out)
    {
        ForEachAttachment(world, root, [&](EntityId entity, const Attachment& attachment) {
            if (attachment.Mount == mount && entity != mount)
                out.push_back(entity);
        });
    }

    // Everything `entity` wears or carries, however deep, is drawn as part of `body`.
    void PresentWearablesWith(World& world, EntityId entity, EntityId body)
    {
        std::vector<EntityId> worn;
        QueueMountedOn(world, entity, entity, worn);
        if (const EntityId root = RootThrough(world, entity); root != entity)
            QueueMountedOn(world, root, entity, worn);
        for (const EntityId wearable : worn)
        {
            if (PresentedWith* with = world.TryGet<PresentedWith>(wearable))
                with->Root = body;
            PresentWearablesWith(world, wearable, body);
        }
    }

    bool MountsOn(const World& world, EntityId mount, EntityId attached)
    {
        for (EntityId at = mount; at.IsValid();)
        {
            if (at == attached)
                return true;
            const Attachment* attachment = world.TryGet<Attachment>(at);
            if (attachment == nullptr || attachment->Mount == at)
                return false;
            at = attachment->Mount;
        }
        return false;
    }

    // Takes `entity` out of its root's list. Field writes only, so a hook may.
    void Unlink(World& world, EntityId entity, EntityId root, EntityId next)
    {
        AttachmentSet* set = world.IsAlive(root) ? world.TryGet<AttachmentSet>(root) : nullptr;
        if (set == nullptr)
            return;
        if (set->First == entity)
        {
            set->First = next;
            return;
        }
        for (EntityId at = set->First; at.IsValid() && world.IsAlive(at);)
        {
            Attachment* attachment = world.TryGet<Attachment>(at);
            if (attachment == nullptr)
                return;
            if (attachment->Next == entity)
            {
                attachment->Next = next;
                return;
            }
            at = attachment->Next;
        }
    }

    void DrainPendingDestroy(World& world)
    {
        AttachmentRuntime* runtime = RuntimeOf(world);
        if (runtime == nullptr)
            return;
        // Destroying one may queue what is mounted on it; the swap keeps the
        // list stable while that happens.
        std::vector<EntityId> batch;
        while (!runtime->PendingDestroy.empty())
        {
            batch.swap(runtime->PendingDestroy);
            for (const EntityId entity : batch)
                if (world.IsAlive(entity))
                    world.DestroyEntity(entity);
            batch.clear();
        }
    }

    // Moves an attachment, and whatever is mounted on it, onto another root's
    // list and into that root's partition.
    void Reroot(World& world, EntityId entity, EntityId root)
    {
        const Attachment& attachment = *world.TryGet<Attachment>(entity);
        const EntityId previous = attachment.Root;
        std::vector<EntityId> mounted;
        QueueMountedOn(world, previous, entity, mounted);
        Unlink(world, entity, previous, attachment.Next);
        if (world.TryGet<AttachmentSet>(root) == nullptr)
            world.AddComponent<AttachmentSet>(root);
        if (world.GetEntityPartition(entity) != world.GetEntityPartition(root))
            (void)world.MoveEntityToPartition(entity, world.GetEntityPartition(root));
        // Read again: the add and the move both relocate rows.
        Attachment& moved = *world.TryGet<Attachment>(entity);
        AttachmentSet& set = *world.TryGet<AttachmentSet>(root);
        moved.Root = root;
        moved.Next = set.First;
        set.First = entity;
        if (PresentedWith* with = world.TryGet<PresentedWith>(entity))
            with->Root = OutermostBody(world, root);
        for (const EntityId child : mounted)
            Reroot(world, child, root);
    }

    template <typename T>
    void AddOrAssign(World& world, EntityId entity, const T& value)
    {
        if (T* existing = world.TryGet<T>(entity))
            *existing = value;
        else
            world.AddComponent<T>(entity, value);
    }

    // A socket belongs to the root's rig, so an attachment at one is mounted on the root.
    EntityId MountOf(const MeshAttachmentSpec& spec)
    {
        return spec.Socket.empty() && spec.Mount.IsValid() ? spec.Mount : spec.Root;
    }

    // Shared by both kinds of attach once the binding is known.
    AttachResult Link(World& world, EntityId root, EntityId mount, EntityId attached, Attachment fields)
    {
        if (!AttachmentsInstalled(world))
            return AttachResult::NotPresenting;
        if (!world.IsAlive(root) || !world.IsAlive(mount) || !world.IsAlive(attached) || attached == root)
            return AttachResult::NoRoot;
        if (!IsCosmetic(world, attached))
            return AttachResult::NotCosmetic;
        if (MountsOn(world, mount, attached))
            return AttachResult::MountCycle;

        bool rerooted = false;
        if (const Attachment* existing = world.TryGet<Attachment>(attached); existing != nullptr && existing->Root != root)
        {
            Reroot(world, attached, root);
            rerooted = true;
        }
        const bool sameRoot = world.TryGet<Attachment>(attached) != nullptr;

        if (world.GetEntityPartition(attached) != world.GetEntityPartition(mount))
            (void)world.MoveEntityToPartition(attached, world.GetEntityPartition(mount));
        if (world.TryGet<LocalTransform>(attached) == nullptr)
            (void)ComponentStorageTraits<LocalTransform>::Add(world, attached, LocalTransform{});
        AddOrAssign(world, attached, Parent{ mount });
        // A body that is itself worn is excluded with the body wearing it, and so
        // is whatever it already wears.
        const EntityId body = OutermostBody(world, mount);
        AddOrAssign(world, attached, PresentedWith{ body });
        PresentWearablesWith(world, attached, body);

        // Every structural step above may have moved the rows; nothing read
        // before them is used after.
        fields.Root = root;
        fields.Mount = mount;
        if (sameRoot)
        {
            Attachment& current = *world.TryGet<Attachment>(attached);
            fields.Next = current.Next;
            current = fields;
        }
        else
        {
            if (world.TryGet<AttachmentSet>(root) == nullptr)
                world.AddComponent<AttachmentSet>(root);
            AttachmentSet& set = *world.TryGet<AttachmentSet>(root);
            fields.Next = set.First;
            set.First = attached;
            world.AddComponent<Attachment>(attached, fields);
        }
        if (fields.Binding == AttachmentBinding::Origin)
            world.TryGet<LocalTransform>(attached)->Value = fields.Offset;
        return sameRoot && !rerooted ? AttachResult::Updated : AttachResult::Attached;
    }

    void ReportLost(AttachmentRuntime& runtime, EntityId entity, const Attachment& attachment)
    {
        if (runtime.Log != nullptr)
            runtime.Log->Warn("attachment_socket_lost: entity {}:{} stays where it was; no rig it can be placed by has "
                              "a socket named '{}'.",
                              entity.Index, entity.Generation, attachment.Socket.View());
    }

    // Moves what is at a socket to the entity that now answers for it: a stand-in
    // that came, went or was replaced since the last frame.
    void FollowStandIns(World& world, AttachmentRuntime& runtime)
    {
        runtime.MayRemount.clear();
        const World& reader = world;
        runtime.Placed->ForEachChunk([&](auto& view) {
            const auto attachments = view.template Read<Attachment>();
            for (std::uint32_t i = 0; i < view.Count(); ++i)
            {
                const Attachment& at = attachments[i];
                if (at.Binding != AttachmentBinding::Origin && reader.IsAlive(at.Root)
                    && (at.Mount != at.Root || StandInOf(reader, at.Root).IsValid()))
                    runtime.MayRemount.push_back(view.Entity(i));
            }
        });
        for (const EntityId entity : runtime.MayRemount)
        {
            Attachment fields = *reader.TryGet<Attachment>(entity);
            const EntityId body = SocketBodyOf(world, fields.Root, fields.Socket.View());
            if (body == fields.Mount)
                continue;
            if (BindSocket(world, body, fields) != AttachResult::Attached)
            {
                fields.Binding = AttachmentBinding::Lost;
                ReportLost(runtime, entity, fields);
            }
            (void)Link(world, fields.Root, body, entity, fields);
        }
    }

    // Binds again what a rig reload moved, or marks it lost where it is.
    void RebindReloaded(World& world, AttachmentRuntime& runtime)
    {
        for (const EntityId entity : runtime.Rebind)
        {
            Attachment* attachment = world.TryGet<Attachment>(entity);
            const AnimBoundRig* rig = attachment != nullptr ? BoundRigOf(world, attachment->Mount) : nullptr;
            if (rig == nullptr || BindSocket(world, attachment->Mount, *attachment) == AttachResult::Attached)
                continue;
            attachment->RigGeneration = rig->Generation;
            if (attachment->Binding == AttachmentBinding::Joint)
                ReportLost(runtime, entity, *attachment);
            attachment->Binding = AttachmentBinding::Lost;
        }
    }
}

namespace
{
    struct CreatedPlacement
    {
        EntityId Root;
        EntityId Mount;
        std::string_view Socket;
        const AttachPlacement& Placement;
    };

    template <typename Content>
    EntityId CreateAttached(World& world, const CreatedPlacement& at, const Content& content, AttachResult* result)
    {
        const auto report = [&](AttachResult why) {
            if (result != nullptr)
                *result = why;
        };
        if (!AttachmentsInstalled(world))
        {
            report(AttachResult::NotPresenting);
            return {};
        }
        if (!world.IsAlive(at.Root))
        {
            report(AttachResult::NoRoot);
            return {};
        }
        const EntityId entity = world.CreateEntity(world.GetEntityPartition(at.Root));
        world.AddComponent<Content>(entity, content);
        const AttachResult attached = at.Socket.empty() ? AttachToOrigin(world, at.Mount, entity, at.Placement)
                                                        : AttachToSocket(world, at.Root, at.Socket, entity, at.Placement);
        report(attached);
        if (attached == AttachResult::Attached)
            return entity;
        world.DestroyEntity(entity);
        return {};
    }
}

void ComponentTraits<AttachmentSet>::OnRemove(const AttachmentSet& set, World& world, EntityId)
{
    AttachmentRuntime* runtime = RuntimeOf(world);
    if (runtime == nullptr)
        return;
    for (EntityId at = set.First; at.IsValid() && world.IsAlive(at);)
    {
        runtime->PendingDestroy.push_back(at);
        const Attachment* attachment = world.TryGet<Attachment>(at);
        at = attachment != nullptr ? attachment->Next : EntityId{};
    }
}

void ComponentTraits<Attachment>::OnRemove(const Attachment& attachment, World& world, EntityId entity)
{
    Unlink(world, entity, attachment.Root, attachment.Next);
    if (AttachmentRuntime* runtime = RuntimeOf(world))
        QueueMountedOn(world, attachment.Root, entity, runtime->PendingDestroy);
}

AttachResult AttachToSocket(World& world, EntityId root, std::string_view socket, EntityId attached,
                            const AttachPlacement& placement)
{
    if (!AttachmentsInstalled(world))
        return AttachResult::NotPresenting;
    if (!world.IsAlive(root))
        return AttachResult::NoRoot;
    Attachment fields;
    fields.Owner = placement.Owner;
    fields.Socket = socket;
    fields.Offset = placement.Offset;
    const EntityId body = SocketBodyOf(world, root, socket);
    if (const AttachResult bound = BindSocket(world, body, fields); bound != AttachResult::Attached)
        return bound;
    return Link(world, root, body, attached, fields);
}

AttachResult AttachToOrigin(World& world, EntityId mount, EntityId attached, const AttachPlacement& placement)
{
    if (!AttachmentsInstalled(world))
        return AttachResult::NotPresenting;
    if (!world.IsAlive(mount))
        return AttachResult::NoRoot;
    Attachment fields;
    fields.Owner = placement.Owner;
    fields.Offset = placement.Offset;
    fields.Binding = AttachmentBinding::Origin;
    return Link(world, RootThrough(world, mount), mount, attached, fields);
}

void Detach(World& world, EntityId attached)
{
    const Attachment* attachment = world.IsAlive(attached) ? world.TryGet<Attachment>(attached) : nullptr;
    if (attachment == nullptr)
        return;
    const EntityId root = attachment->Root;
    std::vector<EntityId> mounted;
    QueueMountedOn(world, root, attached, mounted);
    for (const EntityId child : mounted)
        Reroot(world, child, attached);
    // Its own hook unlinks it; what it carried is already off the old list.
    world.RemoveComponent<Attachment>(attached);
    world.RemoveComponent<PresentedWith>(attached);
    if (world.TryGet<Parent>(attached) != nullptr)
    {
        const Transform3f pose = world.TryGet<WorldTransform>(attached)->Value;
        world.RemoveComponent<Parent>(attached);
        world.TryGet<LocalTransform>(attached)->Value = pose;
    }
    ForEachAttachment(world, attached, [&](EntityId child, const Attachment&) {
        world.TryGet<PresentedWith>(child)->Root = attached;
    });
}

void DestroyAttachment(World& world, EntityId attached)
{
    if (!world.IsAlive(attached) || world.TryGet<Attachment>(attached) == nullptr)
        return;
    world.DestroyEntity(attached);
    DrainPendingDestroy(world);
}

void DestroyAttachmentsOf(World& world, PresentationWriterId writer)
{
    if (!world.IsRegistered<Attachment>())
        return;
    std::vector<EntityId> owned;
    Query<Read<Attachment>> all(world);
    all.ForEachChunk([&](auto& view) {
        const auto attachments = view.template Read<Attachment>();
        for (std::uint32_t i = 0; i < view.Count(); ++i)
            if (attachments[i].Owner.Writer == writer)
                owned.push_back(view.Entity(i));
    });
    for (const EntityId entity : owned)
        DestroyAttachment(world, entity);
}

EntityId CreateMeshAttachment(World& world, const MeshAttachmentSpec& spec, AttachResult* result)
{
    StaticMeshComponent mesh;
    mesh.Mesh = spec.Mesh;
    mesh.Materials = spec.Materials;
    mesh.Visible = spec.Visible;
    mesh.CastShadows = spec.CastShadows;
    mesh.AffectsBakedLighting = false;
    return CreateAttached(world, { spec.Root, MountOf(spec), spec.Socket, spec.Placement }, mesh, result);
}

EntityId CreateLightAttachment(World& world, const LightAttachmentSpec& spec, AttachResult* result)
{
    return CreateAttached(world, { spec.Root, spec.Root, spec.Socket, spec.Placement }, spec.Light, result);
}

bool IsAttached(const World& world, EntityId attached)
{
    const Attachment* attachment = world.IsAlive(attached) ? world.TryGet<Attachment>(attached) : nullptr;
    return attachment != nullptr && world.IsAlive(attachment->Root) && world.IsAlive(WornOn(*attachment));
}

EntityId WornOn(const Attachment& attachment)
{
    return attachment.Binding == AttachmentBinding::Origin ? attachment.Mount : attachment.Root;
}

AttachResult MoveAttachment(World& world, EntityId attached, EntityId root, EntityId mount, std::string_view socket,
                            const AttachPlacement& placement)
{
    if (!IsAttached(world, attached))
        return AttachResult::NoRoot;
    const Attachment* current = world.TryGet<Attachment>(attached);
    const EntityId wornOn = socket.empty() ? mount : root;
    if (WornOn(*current) == wornOn && current->Socket.View() == socket
        && current->Offset == placement.Offset && current->Owner == placement.Owner)
        return AttachResult::Updated;
    const AttachResult moved = socket.empty() ? AttachToOrigin(world, mount, attached, placement)
                                              : AttachToSocket(world, root, socket, attached, placement);
    return moved == AttachResult::Attached ? AttachResult::Updated : moved;
}

AttachResult UpdateMeshAttachment(World& world, EntityId attached, const MeshAttachmentSpec& spec)
{
    if (!world.IsAlive(attached) || world.TryGet<StaticMeshComponent>(attached) == nullptr)
        return AttachResult::NoRoot;
    const AttachResult moved =
        MoveAttachment(world, attached, spec.Root, MountOf(spec), spec.Socket, spec.Placement);
    if (moved != AttachResult::Updated)
        return moved;

    const StaticMeshComponent* drawn = world.TryGet<StaticMeshComponent>(attached);
    if (drawn->Mesh != spec.Mesh || drawn->Materials != spec.Materials || drawn->Visible != spec.Visible
        || drawn->CastShadows != spec.CastShadows)
    {
        StaticMeshComponent mesh = *drawn;
        mesh.Mesh = spec.Mesh;
        mesh.Materials = spec.Materials;
        mesh.Visible = spec.Visible;
        mesh.CastShadows = spec.CastShadows;
        (void)world.ReplaceComponent<StaticMeshComponent>(attached, mesh);
    }
    return AttachResult::Updated;
}

EntityId FindAttachment(const World& world, EntityId root, const PresentationOwner& owner)
{
    EntityId found;
    ForEachAttachment(world, root, [&](EntityId entity, const Attachment& attachment) {
        if (!found.IsValid() && attachment.Owner == owner)
            found = entity;
    });
    return found;
}

void InstallAttachments(World& world, Logger* log)
{
    if (AttachmentsInstalled(world))
        return;
    AttachmentRuntime& runtime = world.AddResource<AttachmentRuntime>();
    runtime.Log = log;
    // An attachment carries Parent{mount}, so the Parent follower carries it with its root.
    InstallParentFollower(world);
}

bool AttachmentsInstalled(const World& world)
{
    return world.TryGetResource<AttachmentRuntime>() != nullptr && world.IsRegistered<Attachment>();
}

void PlaceAttachments(World& world, double presentationAlpha)
{
    AttachmentRuntime* runtime = RuntimeOf(world);
    if (runtime == nullptr || !world.IsRegistered<Attachment>())
        return;
    DrainPendingDestroy(world);

    if (runtime->QueryWorld != &world)
    {
        runtime->Placed.emplace(world);
        runtime->QueryWorld = &world;
    }
    FollowStandIns(world, *runtime);
    const AnimPosePool* pool = world.TryGetResource<AnimPosePool>();
    const AnimRigBindings* bindings = world.TryGetResource<AnimRigBindings>();
    const SkeletonCache* skeletons = bindings != nullptr ? bindings->SkeletonSource() : nullptr;
    const bool posed = world.IsRegistered<AnimPoseState>();

    runtime->Rebind.clear();
    const World& reader = world;
    runtime->Placed->ForEachChunk([&](auto& view) {
        const auto locals = view.template Write<LocalTransform>();
        const auto attachments = view.template Read<Attachment>();
        for (std::uint32_t i = 0; i < view.Count(); ++i)
        {
            const Attachment& attachment = attachments[i];
            if (attachment.Binding == AttachmentBinding::Origin || !reader.IsAlive(attachment.Root))
                continue;
            const AnimPoseState* state = posed ? reader.TryGet<AnimPoseState>(attachment.Mount) : nullptr;
            if (state != nullptr && state->BindingGeneration != 0 && state->BindingGeneration != attachment.RigGeneration)
            {
                runtime->Rebind.push_back(view.Entity(i));
                continue;
            }
            const SkeletonData* skeleton = skeletons != nullptr ? skeletons->Get(attachment.Skeleton) : nullptr;
            if (attachment.Binding == AttachmentBinding::Lost || skeleton == nullptr
                || attachment.Joint >= skeleton->Joints.size())
                continue;

            const AnimPosePool::Slot* slot =
                state != nullptr && pool != nullptr ? pool->Find(state->Slot, attachment.Mount) : nullptr;
            const Mat4 joint = PresentedJointModel(slot, attachment.Skeleton, *skeleton, attachment.Joint,
                                                   presentationAlpha, runtime->BindPose);
            locals[i].Value = Transform3f::FromMat4(joint) * attachment.SocketOffset * attachment.Offset;
        }
    });

    DrainPendingDestroy(world);
    RebindReloaded(world, *runtime);
}

std::optional<Transform3f> PresentedSocketPose(World& world, EntityId root, std::string_view socket,
                                               double presentationAlpha)
{
    if (!world.IsAlive(root))
        return std::nullopt;
    root = SocketBodyOf(world, root, socket);
    const AnimBoundRig* rig = BoundRigOf(world, root);
    const RigSocketIndex index = rig != nullptr ? rig->FindSocket(socket) : RigSocketIndex{};
    const AnimRigBindings* bindings = world.TryGetResource<AnimRigBindings>();
    const SkeletonCache* skeletons = bindings != nullptr ? bindings->SkeletonSource() : nullptr;
    const SkeletonData* skeleton = skeletons != nullptr && rig != nullptr ? skeletons->Get(rig->Skeleton) : nullptr;
    if (!index.IsValid() || skeleton == nullptr)
        return std::nullopt;
    const AnimBoundSocket& bound = rig->Sockets[index.Value];
    if (bound.Joint >= skeleton->Joints.size())
        return std::nullopt;

    const AnimPoseState* state = world.IsRegistered<AnimPoseState>() ? world.TryGet<AnimPoseState>(root) : nullptr;
    const AnimPosePool* pool = world.TryGetResource<AnimPosePool>();
    const AnimPosePool::Slot* slot = state != nullptr && pool != nullptr ? pool->Find(state->Slot, root) : nullptr;
    std::vector<Mat4> bindScratch;
    const Mat4 joint = PresentedJointModel(slot, rig->Skeleton, *skeleton, bound.Joint, presentationAlpha, bindScratch);
    return PresentationPoseOf(world, root, presentationAlpha) * Transform3f::FromMat4(joint) * bound.Offset;
}
