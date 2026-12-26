#pragma once

#include "actions/ActionCatalog.h"
#include "actions/ActionContext.h"
#include "data/DataSubtypeAuthoring.h"
#include "presenters/StageOrbit.h"
#include "prompts/PromptQueue.h"
#include "viewport/OrbitCamera.h"
#include "workspaces/ExplorerTable.h"
#include "workspaces/IWorkspace.h"
#include "workspaces/SelectionRevision.h"
#include "workspaces/TreeOutline.h"
#include "workspaces/WorkspaceTimeline.h"

#include <render/extract/ParticleExtraction.h>

#include <math/geometry/2d/Rect2d.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>

class ContentPicture;
class CurveLanes;
class DataCreation;
class DataDocument;
class DataDocumentSheet;
class DataDocumentStore;
class DataProperties;
class DocumentSourceSet;
class Engine;
class ParticleEffectWorkbench;
enum class EmitterEditResult : std::uint8_t;
class ParticleLifeCurves;
class ParticlePreviewControls;
class ParticlePreviewReadout;
class ParticlePreviewRenderFeature;
class ParticlePreviewSession;
class ProblemList;
class ProjectFileSteps;
struct ProjectDescriptor;

// A new particle effect, asked where first.
[[nodiscard]] ActionDefinition NewParticleEffectAction();

// The particle workspace (docs/editor/particle-workspace.md): a particle
// effect's emitters edited as data, their curves over life drawn and dragged,
// and the effect played by the real particle runtime in a preview of its own.
class ParticleWorkspace final : public IWorkspace, public IWorkspaceTimeline
{
public:
    ParticleWorkspace(Engine& engine, const ProjectDescriptor& project, DocumentSourceSet& sources,
                      DataDocumentStore& store, ProjectFileSteps* files, PromptQueue& prompts, ActionCatalog& catalog,
                      ProblemList& problems, const DataSubtypeAuthoringSetup& authorings);
    ~ParticleWorkspace() override;

    ParticleWorkspace(const ParticleWorkspace&) = delete;
    ParticleWorkspace& operator=(const ParticleWorkspace&) = delete;

    void Tick(FrameUpdateContext& ctx) override;
    void SetVisible(bool visible) override;
    void MoveTo(const WorkspaceWindow& window) override;
    void SetContentRect(const Rect2d& content) override { ContentRect = content; }
    [[nodiscard]] bool ClaimPlatformEvent(PlatformEventContext& ctx) override;
    void HandlePlatformEvent(PlatformEventContext& ctx) override;
    [[nodiscard]] bool OwnsDocument(const DocumentRef& document) const override;
    void RevealDocument(const DocumentRef& document) override;
    [[nodiscard]] ActionContext* Actions() override { return &ActionHandlers; }
    [[nodiscard]] WorkspaceDocumentFacet Document() const override;
    void ShowDocument(std::string_view key) override;
    bool OpenAsset(const ProjectFile& file) override;
    [[nodiscard]] std::vector<WorkspaceResourceFacet> Resources() override;
    [[nodiscard]] WorkspaceSelectionFacet Selection() override;
    bool RevealProblem(const Problem& problem) override;
    [[nodiscard]] ExplorerTable* Explorers() override { return &ExplorerRows; }
    [[nodiscard]] IWorkspaceTimeline* Timeline() override { return this; }
    [[nodiscard]] WorkspaceTimelineFacet Facet() override;
    void Scrub(double time, TimelineDrag drag) override;
    void MoveMark(std::string_view, double, TimelineDrag) override {}
    void Pick(std::string_view) override {}

    // For tests: what the workspace presents.
    [[nodiscard]] ParticleEffectWorkbench& Bench() { return *Workbench; }
    [[nodiscard]] ParticlePreviewSession& Preview() { return *Player; }

private:
    enum class CardSubject : std::uint8_t
    {
        Document,
        Creating,
    };

    void DefineActions(ActionCatalog& catalog);
    void DefineExplorers(ActionCatalog& catalog);
    void DefineTransport(ActionCatalog& catalog);
    void RegisterCVars();
    // The preview plays the working document, staged again when it changes.
    void SyncPreview();
    void PublishProblems();
    void ShowStage();
    void ShowCurves();
    void FrameEffect();
    [[nodiscard]] Rect2d CurveArea() const;
    // Whatever is in flight let go of, nothing it moved kept: Escape, a lost
    // focus, a hidden tab, a closing document.
    void Interrupt();
    bool OpenDocument(const std::string& path);
    void AddEmitter();
    void ReportRefusedEmitterEdit(EmitterEditResult result);
    void MoveSelectedEmitter(int places);

    std::unique_ptr<ParticleEffectWorkbench> Workbench;
    std::unique_ptr<DataDocumentSheet> Sheet;
    DataSubtypeAuthoringRegistry Authoring;
    SelectionRevision Subjects;
    std::unique_ptr<DataProperties> EmitterFields;
    std::unique_ptr<DataProperties> KeyFields;
    std::unique_ptr<ParticleLifeCurves> Curves;
    std::unique_ptr<ParticlePreviewSession> Player;
    std::unique_ptr<ParticlePreviewControls> Controls;
    std::unique_ptr<ParticlePreviewReadout> Readout;
    std::unique_ptr<DataCreation> Creation;
    const DataDocument* Previewed = nullptr;
    std::uint64_t PreviewedRevision = 0;
    Engine& EngineRef;
    ParticlePreviewRenderFeature* Stage = nullptr;
    std::unique_ptr<ContentPicture> Picture;
    std::unique_ptr<CurveLanes> Lanes;
    ParticleExtractor Extractor;
    OrbitCamera Camera{ .Target = { 0.0f, 0.5f, 0.0f }, .Yaw = 0.7f, .Pitch = 0.35f, .Distance = 5.0f };
    StageOrbitDrag Orbit;
    bool Framed = false;
    DocumentSourceSet& Sources;
    ProblemList& Problems;
    PromptQueue::Asker Prompts;
    ActionContext ActionHandlers;
    ExplorerTable ExplorerRows;
    TreeOutline EffectOutline;
    TreeOutline EmitterOutline;
    CardSubject Subject = CardSubject::Document;
    Rect2d ContentRect{};
    bool Visible = false;
};
