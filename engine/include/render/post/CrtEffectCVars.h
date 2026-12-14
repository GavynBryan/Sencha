#pragma once

class ConsoleRegistry;
class PostEffectCatalog;
class World;

// The player's CRT settings, "render.crt.enabled" and "render.crt.intensity", and
// the tunables of the look under "render.crt.". A change holds "sencha.crt" on
// `world` at the new values, or lets it go. Registers nothing when the catalog has
// no such effect. Docs: docs/renderer/post-effects.md.
void RegisterCrtEffectCVars(ConsoleRegistry& registry, World& world, const PostEffectCatalog& effects);
