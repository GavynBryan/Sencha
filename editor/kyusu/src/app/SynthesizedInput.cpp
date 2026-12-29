#include "app/SynthesizedInput.h"

#include "properties/SettingProperties.h"

#include <core/console/ConsoleRegistry.h>
#include <core/console/ConsoleTypes.h>

#include <SDL3/SDL_keyboard.h>

#include <charconv>
#include <optional>
#include <string>
#include <string_view>

namespace
{
bool ParseFloat(std::string_view text, float& out)
{
    const std::optional<double> parsed = ParseNumber(text);
    out = static_cast<float>(parsed.value_or(0.0));
    return parsed.has_value();
}

bool ParseFrame(std::span<const std::string> args, std::size_t at, std::uint64_t& out)
{
    if (args.size() <= at)
        return true;
    const std::string& text = args[at];
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), out);
    return error == std::errc{} && end == text.data() + text.size();
}

bool ParseDown(std::span<const std::string> args, std::size_t at, bool& down)
{
    if (args.size() <= at || (args[at] != "down" && args[at] != "up"))
        return false;
    down = args[at] == "down";
    return true;
}

// Zero for a name that is no button.
Uint8 ButtonNamed(std::string_view name)
{
    return name == "left" ? SDL_BUTTON_LEFT : name == "right" ? SDL_BUTTON_RIGHT : name == "middle" ? SDL_BUTTON_MIDDLE : 0;
}

SDL_Keymod ModifierOf(SDL_Keycode key)
{
    switch (key)
    {
    case SDLK_LSHIFT: return SDL_KMOD_LSHIFT;
    case SDLK_RSHIFT: return SDL_KMOD_RSHIFT;
    case SDLK_LCTRL:  return SDL_KMOD_LCTRL;
    case SDLK_RCTRL:  return SDL_KMOD_RCTRL;
    case SDLK_LALT:   return SDL_KMOD_LALT;
    case SDLK_RALT:   return SDL_KMOD_RALT;
    default:          return SDL_KMOD_NONE;
    }
}
} // namespace

SynthesizedInput::~SynthesizedInput()
{
    if (Exclusive)
        SDL_SetEventFilter(nullptr, nullptr);
}

bool SDLCALL SynthesizedInput::OnlyScripted(void* self, SDL_Event* event)
{
    const auto* input = static_cast<const SynthesizedInput*>(self);
    // SDL folds a real key into its modifier state before the event gets here, and
    // the editor reads that state for pointer events, which carry none; so whatever
    // arrives from the platform, the script's modifiers are put back.
    if (!input->Pushing)
        SDL_SetModState(input->Modifiers);
    switch (event->type)
    {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
    case SDL_EVENT_TEXT_INPUT:
    case SDL_EVENT_MOUSE_MOTION:
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
    case SDL_EVENT_MOUSE_WHEEL:
        return input->Pushing;
    default:
        return true;
    }
}

void SynthesizedInput::Register(ConsoleRegistry& registry, std::function<std::uint32_t()> window)
{
    registry.RegisterCommand({
        .Name = "input.exclusive",
        .Owner = "editor",
        .Usage = "input.exclusive",
        .Help = "From here on, only what a script asks for reaches the editor. An unattended run still opens "
                "a real window, and the pointer, wheel and keys of whoever is at the desk would reach it too.",
        .Callback = [this](ConsoleExecutionContext&, std::span<const std::string>) {
            Exclusive = true;
            SDL_SetEventFilter(&SynthesizedInput::OnlyScripted, this);
            return ConsoleResult{};
        },
    });
    RegisterKeys(registry, window);
    RegisterPointer(registry, window);
}

void SynthesizedInput::RegisterKeys(ConsoleRegistry& registry, const std::function<std::uint32_t()>& window)
{
    registry.RegisterCommand({
        .Name = "input.key",
        .Owner = "editor",
        .Usage = "input.key <key name> <down|up> [frame]",
        .Help = "Press or release a key on the main window, as the platform would report it. With a frame "
                "number, waits until that frame.",
        .Callback = [this, window](ConsoleExecutionContext&, std::span<const std::string> args) {
            ConsoleResult result;
            const SDL_Keycode key = args.empty() ? SDLK_UNKNOWN : SDL_GetKeyFromName(args[0].c_str());
            bool down = false;
            std::uint64_t frame = Frame;
            if (key == SDLK_UNKNOWN || !ParseDown(args, 1, down) || !ParseFrame(args, 2, frame))
            {
                result.Status = ConsoleStatus::InvalidArguments;
                result.Error("usage: input.key <key name> <down|up> [frame]");
                return result;
            }
            SDL_Event event{};
            event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
            event.key.windowID = window();
            event.key.key = key;
            event.key.scancode = SDL_GetScancodeFromKey(key, nullptr);
            event.key.down = down;
            Queue.push_back({ frame, event });
            return result;
        },
    });
    registry.RegisterCommand({
        .Name = "input.text",
        .Owner = "editor",
        .Usage = "input.text <text> [frame]",
        .Help = "Type text into whatever has the main window's keys, as the platform would report it: the characters "
                "alone, where a key such as Return is input.key's. With a frame number, waits until that frame.",
        .Callback = [this, window](ConsoleExecutionContext&, std::span<const std::string> args) {
            ConsoleResult result;
            std::uint64_t frame = Frame;
            if (args.empty() || !ParseFrame(args, 1, frame))
            {
                result.Status = ConsoleStatus::InvalidArguments;
                result.Error("usage: input.text <text> [frame]");
                return result;
            }
            PointedAt.push_back(args[0]);
            SDL_Event event{};
            event.type = SDL_EVENT_TEXT_INPUT;
            event.text.windowID = window();
            event.text.text = PointedAt.back().c_str();
            Queue.push_back({ frame, event });
            return result;
        },
    });
}

void SynthesizedInput::RegisterPointer(ConsoleRegistry& registry, const std::function<std::uint32_t()>& window)
{
    registry.RegisterCommand({
        .Name = "input.pointer",
        .Owner = "editor",
        .Usage = "input.pointer <x> <y> [frame]",
        .Help = "Move the pointer to window pixel (x, y) on the main window. With a frame number, waits until "
                "that frame.",
        .Callback = [this, window](ConsoleExecutionContext&, std::span<const std::string> args) {
            ConsoleResult result;
            float x = 0.0f;
            float y = 0.0f;
            std::uint64_t frame = Frame;
            if (args.size() < 2 || !ParseFloat(args[0], x) || !ParseFloat(args[1], y) || !ParseFrame(args, 2, frame))
            {
                result.Status = ConsoleStatus::InvalidArguments;
                result.Error("usage: input.pointer <x> <y> [frame]");
                return result;
            }
            SDL_Event event{};
            event.type = SDL_EVENT_MOUSE_MOTION;
            event.motion.windowID = window();
            event.motion.x = x;
            event.motion.y = y;
            Queue.push_back({ frame, event });
            return result;
        },
    });
    registry.RegisterCommand({
        .Name = "input.button",
        .Owner = "editor",
        .Usage = "input.button <left|right|middle> <down|up> [frame]",
        .Help = "Press or release a mouse button where the pointer last moved. With a frame number, waits until "
                "that frame.",
        .Callback = [this, window](ConsoleExecutionContext&, std::span<const std::string> args) {
            ConsoleResult result;
            std::uint64_t frame = Frame;
            const Uint8 button = args.empty() ? 0 : ButtonNamed(args[0]);
            bool down = false;
            if (button == 0 || !ParseDown(args, 1, down) || !ParseFrame(args, 2, frame))
            {
                result.Status = ConsoleStatus::InvalidArguments;
                result.Error("usage: input.button <left|right|middle> <down|up> [frame]");
                return result;
            }
            SDL_Event event{};
            event.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
            event.button.windowID = window();
            event.button.button = button;
            event.button.down = down;
            event.button.clicks = 1;
            Queue.push_back({ frame, event });
            return result;
        },
    });
    registry.RegisterCommand({
        .Name = "input.wheel",
        .Owner = "editor",
        .Usage = "input.wheel <dy> [frame]",
        .Help = "Turn the mouse wheel by <dy> notches (positive away from the person) where the pointer last "
                "moved on the main window. With a frame number, waits until that frame.",
        .Callback = [this, window](ConsoleExecutionContext&, std::span<const std::string> args) {
            ConsoleResult result;
            float notches = 0.0f;
            std::uint64_t frame = Frame;
            if (args.empty() || !ParseFloat(args[0], notches) || !ParseFrame(args, 1, frame))
            {
                result.Status = ConsoleStatus::InvalidArguments;
                result.Error("usage: input.wheel <dy> [frame]");
                return result;
            }
            SDL_Event event{};
            event.type = SDL_EVENT_MOUSE_WHEEL;
            event.wheel.windowID = window();
            event.wheel.y = notches;
            event.wheel.direction = SDL_MOUSEWHEEL_NORMAL;
            Queue.push_back({ frame, event });
            return result;
        },
    });
    registry.RegisterCommand({
        .Name = "input.drop",
        .Owner = "editor",
        .Usage = "input.drop <file> [frame]",
        .Help = "Drop a file from outside on the main window where the pointer last moved, as the platform "
                "would report it. With a frame number, waits until that frame.",
        .Callback = [this, window](ConsoleExecutionContext&, std::span<const std::string> args) {
            ConsoleResult result;
            std::uint64_t frame = Frame;
            if (args.empty() || !ParseFrame(args, 1, frame))
            {
                result.Status = ConsoleStatus::InvalidArguments;
                result.Error("usage: input.drop <file> [frame]");
                return result;
            }
            PointedAt.push_back(args[0]);
            SDL_Event event{};
            event.type = SDL_EVENT_DROP_FILE;
            event.drop.windowID = window();
            event.drop.data = PointedAt.back().c_str();
            Queue.push_back({ frame, event });
            return result;
        },
    });
}

void SynthesizedInput::Advance()
{
    for (auto it = Queue.begin(); it != Queue.end();)
    {
        if (it->AtFrame > Frame)
        {
            ++it;
            continue;
        }
        SDL_Event event = it->Event;
        // A button lands where the pointer is, and a move says how far it went
        // and which buttons are held, as a real one does.
        if (event.type == SDL_EVENT_MOUSE_MOTION)
        {
            event.motion.xrel = event.motion.x - PointerX;
            event.motion.yrel = event.motion.y - PointerY;
            event.motion.state = Buttons;
            PointerX = event.motion.x;
            PointerY = event.motion.y;
        }
        else if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN || event.type == SDL_EVENT_MOUSE_BUTTON_UP)
        {
            event.button.x = PointerX;
            event.button.y = PointerY;
            if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN)
                Buttons |= SDL_BUTTON_MASK(event.button.button);
            else
                Buttons &= ~SDL_BUTTON_MASK(event.button.button);
        }
        else if (event.type == SDL_EVENT_MOUSE_WHEEL)
        {
            event.wheel.mouse_x = PointerX;
            event.wheel.mouse_y = PointerY;
        }
        else if (event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP)
        {
            // A held modifier holds for everything after it, a click included.
            if (const SDL_Keymod bit = ModifierOf(event.key.key); bit != SDL_KMOD_NONE)
            {
                Modifiers = event.key.down ? static_cast<SDL_Keymod>(Modifiers | bit)
                                           : static_cast<SDL_Keymod>(Modifiers & ~bit);
                SDL_SetModState(Modifiers);
            }
            event.key.mod = Modifiers;
        }
        Pushing = true;
        (void)SDL_PushEvent(&event);
        Pushing = false;
        it = Queue.erase(it);
    }
    ++Frame;
}
