#pragma once

#include <functional>

class ConsoleRegistry;
class PlayRecorder;

// recording.start, recording.stop and recording.save. They can be given on a command line, which is read before the
// systems are there: `recorder` is asked when one runs, and may answer null.
void RegisterPlayRecordingCommands(ConsoleRegistry& console, std::function<PlayRecorder*()> recorder);
