#pragma once

#include <vector>

class AcousticVolumes;
class EditorDocument;
struct CookDiagnostic;

// Every AcousticRoom and AcousticEdge of the document, where the game would have it.
void AddPlacedVolumes(const EditorDocument& document, AcousticVolumes& into);

// One for each that does nothing in the game, because it is on something that is no sensor.
void WarnOfVolumesWithoutSensor(const EditorDocument& document, std::vector<CookDiagnostic>& diagnostics);
