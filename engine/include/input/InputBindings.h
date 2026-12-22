#pragma once

#include <input/InputAction.h>
#include <input/InputControl.h>

#include <cstdint>
#include <string>
#include <vector>

//=============================================================================
// Compiled input bindings
//
// The runtime form of an authored profile: flat tables of controls, transforms
// and dense action indices, with every name already resolved. A resolve pass
// walks these and does no string work, no lookup, and no allocation.
//
// Contexts are slices of one binding array rather than separate objects so a
// pass over the active set stays a linear walk.
//=============================================================================

// How a binding turns its controls into a value.
enum class InputBindingKind : std::uint8_t
{
    // One control drives the action directly. A button gives 0 or 1, the mouse
    // gives its displacement for the pass.
    Direct,
    // Two buttons drive one axis: Controls[0] is the negative end,
    // Controls[1] the positive one.
    AxisPair,
    // Four buttons drive a plane, in the order -X, +X, -Y, +Y. WASD is
    // A, D, S, W: strafe on X, forward on Y.
    Cardinal,
};

// Slot meanings for InputBinding::Controls. Direct uses NegativeX only.
inline constexpr std::size_t kInputBindingControlCount = 4;
inline constexpr std::size_t kBindingNegativeX = 0;
inline constexpr std::size_t kBindingPositiveX = 1;
inline constexpr std::size_t kBindingNegativeY = 2;
inline constexpr std::size_t kBindingPositiveY = 3;

struct InputBinding
{
    std::uint32_t ActionIndex = 0;
    InputBindingKind Kind = InputBindingKind::Direct;
    InputControl Controls[kInputBindingControlCount]{};

    float Scale = 1.0f;
    // How far an analog control must travel before it reads as pressed, when
    // one drives a button action. Ignored otherwise.
    float Threshold = 0.5f;
    // Below this magnitude the control reads as rest. Applied radially for a
    // plane and axially for a scalar, rescaling what is left so the live range
    // still starts at zero instead of stepping.
    float DeadZone = 0.0f;
    bool InvertX = false;
    bool InvertY = false;
    // Clamp a composite to the unit circle, so holding two directions is not
    // faster than holding one. Meaningless for Direct, which passes device
    // displacement through unscaled.
    bool Normalize = true;
};

// Whether a binding of this kind can build its value out of this kind of
// control. A composite combines buttons -- a stick in one corner of WASD would
// contribute its whole displacement to that one direction -- while a direct
// binding takes whatever the action it drives can use.
//
// Orthogonal to BindingProducesType below: this asks what may occupy a slot,
// that asks what the assembled binding can drive. An authoring surface offering
// controls must consult both, and must consult these rather than restating
// them, or the controls it offers drift from the ones the binder accepts.
[[nodiscard]] constexpr bool BindingKindAcceptsControl(InputBindingKind kind,
                                                       InputControlSource source)
{
    switch (kind)
    {
    case InputBindingKind::AxisPair:
    case InputBindingKind::Cardinal:
        return ValueKindOf(source) == InputControlValueKind::Button;
    case InputBindingKind::Direct:
        break;
    }
    return true;
}

// Whether a binding can produce the value an action carries. A button cannot
// describe a plane and the mouse cannot be a button, so a mismatch is an
// authoring error worth failing the load over rather than a control that
// quietly never fires.
[[nodiscard]] constexpr bool BindingProducesType(const InputBinding& binding, InputActionType type)
{
    switch (binding.Kind)
    {
    case InputBindingKind::Direct:
    {
        const InputControlValueKind kind = ValueKindOf(binding.Controls[kBindingNegativeX].Source);
        switch (type)
        {
        case InputActionType::Digital:
            // A trigger drives a button by crossing its threshold, which is how
            // every shooter binds fire on a pad. The wheel cannot: it reports
            // how far it moved, not how far it is held.
            return kind == InputControlValueKind::Button
                || binding.Controls[kBindingNegativeX].Source
                       == InputControlSource::GamepadTrigger;
        case InputActionType::Axis1D:
            return kind == InputControlValueKind::Button || kind == InputControlValueKind::Axis1D;
        case InputActionType::Axis2D:
            return kind == InputControlValueKind::Axis2D;
        }
        return false;
    }
    case InputBindingKind::AxisPair:
        return type == InputActionType::Axis1D;
    case InputBindingKind::Cardinal:
        return type == InputActionType::Axis2D;
    }
    return false;
}

// A runtime-activatable group of bindings.
//
// Priority orders claim, not evaluation: within one frame the highest-priority
// active context that binds a control gets it, and lower contexts see that
// control as absent. Priorities are unique within a profile so the order never
// depends on authoring accident.
// Whether a context is one the engine builds for its shell, and when it resolves.
enum class InputShellContext : std::uint8_t
{
    // An authored context: live while leased, silent while the shell has input
    // suspended.
    None,
    // The shell's Back: live whatever happens, so a pause can always be undone.
    Always,
    // The shell's Accept and directions: live only while the shell has input
    // suspended, so the controls a game binds for play stay the game's.
    WhileSuspended,
};

struct InputContextDefinition
{
    std::string Name;
    std::int32_t Priority = 0;
    std::uint32_t FirstBinding = 0;
    std::uint32_t BindingCount = 0;

    // Set only where the engine builds its shell contexts -- there is no
    // authored key for it. Deliberately not authorable: an authored opt-out is
    // an easy way for a gameplay context to keep firing behind a menu, and the
    // one case it would serve is the case the engine already knows about. A
    // second genuine consumer (a spectator or debug scheme) earns the seam then.
    InputShellContext Shell = InputShellContext::None;
};

struct BoundInputProfile
{
    std::string Name;
    // Sorted by descending priority: a resolve pass walks them in claim order.
    std::vector<InputContextDefinition> Contexts;
    std::vector<InputBinding> Bindings;
    // Action type by dense index, so a resolve pass knows whether to sum
    // contributions or or-them-together without consulting the registry.
    std::vector<InputActionType> ActionTypes;
    // Fire mode by dense index, parallel to ActionTypes and always the same
    // length: a resolve pass indexes both by the same action index without
    // checking either. Anything assembling a profile by hand owes both.
    std::vector<InputActionFireMode> ActionFireModes;

    [[nodiscard]] std::uint32_t ActionCount() const
    {
        return static_cast<std::uint32_t>(ActionTypes.size());
    }

    [[nodiscard]] std::uint32_t FindContext(std::string_view name) const;
};

inline constexpr std::uint32_t kInvalidInputContext = 0xFFFFFFFFu;
