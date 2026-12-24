#pragma once

class AcousticVolumes;
class EditorDocument;

// Every AcousticRoom and AcousticEdge of the document, where the game would have it.
void AddPlacedVolumes(const EditorDocument& document, AcousticVolumes& into);
