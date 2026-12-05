#include <ecs/CommandBuffer.h>
#include <ecs/World.h>

#include <cassert>
#include <vector>

void CommandBuffer::BeginRun()
{
    if (++CurrentRun == 0)
    {
        RunClaims.clear();
        CurrentRun = 1;
    }
}

std::optional<std::uint32_t> CommandBuffer::ClaimForRun(EntityId entity, std::uint32_t item)
{
    if (entity.Index >= RunClaims.size())
        RunClaims.resize(entity.Index + 1);
    RunClaim& claim = RunClaims[entity.Index];
    if (claim.Run == CurrentRun)
        return claim.Item;
    claim = RunClaim{ CurrentRun, item };
    return std::nullopt;
}

void CommandBuffer::Flush()
{
    assert(!W->InQueryScope()
           && "CommandBuffer::Flush called while a query is active.");

    // Detach queued state before executing so a throwing hook cannot replay commands on retry.
    std::vector<Command> commands;
    std::vector<uint8_t> payloadArena;
    commands.swap(Commands);
    payloadArena.swap(PayloadArena);
    EndRecording();

    const auto payloadData = [&payloadArena](const ComponentPayload& payload) -> const void* {
        return payload.HasData ? payloadArena.data() + payload.DataOffset : nullptr;
    };

    std::vector<EntityId> created;
    const auto resolve = [&created](const Command& command) {
        if (command.PendingOrdinal == PendingEntity::InvalidOrdinal)
            return command.Entity;
        assert(command.PendingOrdinal < created.size()
               && "a command addressed a creation that has not run yet");
        return created[command.PendingOrdinal];
    };

    const auto hasAddHook = [this](ComponentId id) {
        const ComponentMeta* meta = W->GetMeta(id);
        return meta != nullptr && meta->OnAddHook != nullptr;
    };
    const auto hasRemoveHook = [this](ComponentId id) {
        const ComponentMeta* meta = W->GetMeta(id);
        return meta != nullptr && meta->OnRemoveHook != nullptr;
    };

    const auto overwrite = [this](EntityId entity, ComponentId id, const void* payload, size_t size) {
        if (size > 0 && payload != nullptr)
            (void)W->ReplaceComponentRaw(entity, id, payload);
    };

    for (size_t i = 0; i < commands.size();)
    {
        const Command& cmd = commands[i];

        if (cmd.Kind == CommandKind::AddComponent
            && !hasAddHook(cmd.Payload.Id)
            && !hasRemoveHook(cmd.Payload.Id))
        {
            const ComponentId id = cmd.Payload.Id;
            const size_t size = cmd.Payload.Size;

            size_t end = i + 1;
            while (end < commands.size()
                   && commands[end].Kind == CommandKind::AddComponent
                   && commands[end].Payload.Id == id
                   && commands[end].Payload.Size == size)
            {
                ++end;
            }

            if (end - i > 1)
            {
                std::vector<ComponentBatchItem> items;
                items.reserve(end - i);
                BeginRun();
                for (size_t j = i; j < end; ++j)
                {
                    const EntityId entity = resolve(commands[j]);
                    if (!W->IsAlive(entity))
                        continue;
                    const void* payload = payloadData(commands[j].Payload);
                    if (W->HasComponent(entity, id))
                    {
                        overwrite(entity, id, payload, size);
                        continue;
                    }
                    const auto item = static_cast<std::uint32_t>(items.size());
                    if (const auto earlier = ClaimForRun(entity, item))
                        items[*earlier].Blob = payload;
                    else
                        items.push_back(ComponentBatchItem{ entity, payload });
                }
                if (!items.empty())
                    W->AddComponentsRawBatch(id, items.data(), items.size(), size);
                i = end;
                continue;
            }
        }

        if (cmd.Kind == CommandKind::RemoveComponent && !hasRemoveHook(cmd.Payload.Id))
        {
            const ComponentId id = cmd.Payload.Id;

            size_t end = i + 1;
            while (end < commands.size()
                   && commands[end].Kind == CommandKind::RemoveComponent
                   && commands[end].Payload.Id == id)
            {
                ++end;
            }

            if (end - i > 1)
            {
                std::vector<EntityId> entities;
                entities.reserve(end - i);
                BeginRun();
                for (size_t j = i; j < end; ++j)
                {
                    const EntityId entity = resolve(commands[j]);
                    if (!W->IsAlive(entity) || !W->HasComponent(entity, id))
                        continue;
                    if (!ClaimForRun(entity, 0).has_value())
                        entities.push_back(entity);
                }
                if (!entities.empty())
                    W->RemoveComponentsRawBatch(id, entities.data(), entities.size());
                i = end;
                continue;
            }
        }

        switch (cmd.Kind)
        {
        case CommandKind::AddComponent:
        {
            const EntityId entity = resolve(cmd);
            if (!W->IsAlive(entity))
                break;
            const void* payload = payloadData(cmd.Payload);
            if (W->HasComponent(entity, cmd.Payload.Id))
            {
                overwrite(entity, cmd.Payload.Id, payload, cmd.Payload.Size);
                break;
            }
            W->AddComponentRaw(entity, cmd.Payload.Id, payload, cmd.Payload.Size);
            break;
        }
        case CommandKind::RemoveComponent:
        {
            const EntityId entity = resolve(cmd);
            if (!W->IsAlive(entity) || !W->HasComponent(entity, cmd.Payload.Id))
                break;
            W->RemoveComponentRaw(entity, cmd.Payload.Id);
            break;
        }
        case CommandKind::DestroyEntity:
        {
            const EntityId entity = resolve(cmd);
            if (!W->IsAlive(entity))
                break;
            W->DestroyEntity(entity);
            break;
        }
        case CommandKind::CreateEntity:
        {
            assert(cmd.PendingOrdinal == created.size()
                   && "creation ordinals must match their execution order");
            created.push_back(W->CreateEntity(cmd.Partition));
            break;
        }
        }

        ++i;
    }
}
