#pragma once

// Starts the platform's socket library on first use. Nothing may open a socket
// in a process where this is false.
[[nodiscard]] bool PlatformSocketsReady();
