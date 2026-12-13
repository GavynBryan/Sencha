#pragma once

#include <render/ShaderCatalog.h>

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// Where an effect runs. Scene effects see linear scene-referred light, before the
// output transform; display effects see what the transform produced; screen
// effects see the finished frame, application UI included.
enum class PostEffectDomain : std::uint8_t
{
    Scene,
    Display,
    Screen,
};

// Bloom is recorded by the engine itself, over passes a single shader cannot express.
enum class PostEffectKind : std::uint8_t
{
    Shader,
    Bloom,
};

struct PostEffectId
{
    std::uint32_t Value = 0;

    [[nodiscard]] bool IsValid() const { return Value != 0; }
    friend bool operator==(PostEffectId, PostEffectId) = default;
};

// A registered effect: a fragment shader against engine/shaders/post_effect.glsli
// and where it runs. Neutral data, so a module registers one with no rendering code.
struct PostEffectDesc
{
    std::string_view Name;
    std::span<const std::uint32_t> FragmentSpirv;
    PostEffectDomain Domain = PostEffectDomain::Display;
    std::int16_t Order = 0;
    PostEffectKind Kind = PostEffectKind::Shader;
};

struct PostEffectType
{
    std::string Name;
    std::vector<std::uint32_t> FragmentSpirv;
    PostEffectDomain Domain = PostEffectDomain::Display;
    std::int16_t Order = 0;
    PostEffectKind Kind = PostEffectKind::Shader;
};

// Every effect type this process can run. Owned by Engine; a game adds to it from
// Game::OnRegisterPostEffects at startup. Docs: docs/renderer/post-effects.md.
class PostEffectCatalog : public ShaderCatalog<PostEffectId, PostEffectType>
{
public:
    // Effects compose in (domain, order), so a taken pair is refused too.
    [[nodiscard]] PostEffectId Register(const PostEffectDesc& desc);
};
