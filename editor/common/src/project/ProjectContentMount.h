#pragma once

class AssetImporterRegistry;
class JobSystem;
class LoggingProvider;
struct ProjectDescriptor;
struct ProjectFileChange;
struct RuntimeAssets;

// Mounts every content root of the project into the asset system: authored
// scan, on-demand import (.png to .stex), then the .cooked overlay. This is the
// same resolution the runtime uses, so a ref an editor resolves is the one the
// cook stamps and the runtime loads.
// `jobs` accelerates any texture cooks the mount performs; null cooks serial.
// False when a source did not import; the log says which.
bool MountProjectContent(const ProjectDescriptor& project,
                         RuntimeAssets& assets,
                         LoggingProvider& logging,
                         JobSystem* jobs = nullptr);

// For a tool with no Engine to mount the engine's own content: that first, then the
// project's over it, the order the runtime reads in. False when one of the project's
// sources did not import.
bool MountEngineAndProjectContent(const ProjectDescriptor& project, RuntimeAssets& assets, LoggingProvider& logging);

// Mounts the editor's own authored UI as a content root: its documents,
// stylesheets and fonts, cooked and registered the same way a project's content
// is. Separate from the project's roots because it ships with the editor and is
// there whether or not a project is open.
void MountEditorContent(RuntimeAssets& assets, LoggingProvider& logging, JobSystem* jobs = nullptr);

// One file a step moved, copied or trashed, mounted as the mount would have
// found it: a file gone loses its record and whatever the cook made of it; a
// file appeared is registered, and imported when an importer claims it.
void MountProjectFileChange(const ProjectFileChange& change,
                            RuntimeAssets& assets,
                            const AssetImporterRegistry& importers,
                            LoggingProvider& logging);
