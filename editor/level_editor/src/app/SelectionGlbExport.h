#pragma once

class EditorWorkspace;
class Logger;
class SdlWindow;

// Writes the selected brush's geometry as binary glTF where a save dialog over
// `window` says; the geometry is baked before the dialog opens, so its answer
// touches no editor state but the log.
void ExportSelectionGlb(SdlWindow& window, EditorWorkspace& workspace, Logger& log);
