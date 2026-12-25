#pragma once

#include <memory>

class Engine;
class SourceReloadRoots;
struct FrameUpdateContext;

// Keeps a running engine's `.sdata` current with its sources, over every root it
// mounted. A development host registers it on Engine::Schedule() before Run; a
// shipped one does not link it.
class SourceReloadSystem
{
public:
    explicit SourceReloadSystem(Engine& engine);
    ~SourceReloadSystem();

    void Init();
    void FrameUpdate(FrameUpdateContext& ctx);
    void Close();

private:
    Engine& Host;
    // From Init to Close: the span the engine's content is up.
    std::unique_ptr<SourceReloadRoots> Sources;
};
