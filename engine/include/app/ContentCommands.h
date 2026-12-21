#pragma once

class ConsoleService;
class Engine;

// `content.mounts` and `content.which`: what is mounted, and which mount an asset is read from.
void RegisterContentCommands(ConsoleService& console, Engine& engine);
