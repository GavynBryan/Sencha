#include "authoring/ParticlePreviewControls.h"

#include "authoring/ParticlePreviewSession.h"
#include "properties/SettingProperties.h"

#include <array>
#include <format>

namespace
{
constexpr std::array<std::string_view, 2> kPlays = { "Whole effect", "Selected emitter only" };
constexpr std::array<std::string_view, 2> kSpaces = { "World", "Local" };
constexpr std::array<std::string_view, 3> kMotions = { "Still", "Around a circle", "Back and forth" };
constexpr double kLargestSeed = 2147483647.0;
} // namespace

std::vector<PropertyNode> ParticlePreviewControls::Nodes() const
{
    std::vector<PropertyNode> nodes;
    nodes.push_back(ChoiceProperty("plays", "Plays", kPlays, Solo ? 1 : 0,
                                   "The whole effect, or only the emitter selected, with the particles it draws "
                                   "in the whole effect."));
    nodes.push_back(NumberProperty("speed", "Playback speed", Preview.Speed(), 0.125, 8.0, 0.125,
                                   "How fast the preview plays; its ticks keep their length."));
    nodes.push_back(ToggleProperty("loop", "Play again when done", Preview.Loops(),
                                   "A finished effect starts again on the next tick."));
    nodes.push_back(NumberProperty("seed", "Seed", static_cast<double>(Preview.Seed()), 1.0, kLargestSeed, 1.0,
                                   "The same seed spawns the same particles."));
    nodes.push_back(ChoiceProperty("space", "Space", kSpaces, Preview.Space() == ParticleSimulationSpace::Local ? 1 : 0,
                                   "World leaves particles behind as the emitter moves; local keeps them with it, as "
                                   "vfx.attach or a placed emitter chooses."));
    const auto motion = static_cast<std::size_t>(Preview.Motion());
    nodes.push_back(ChoiceProperty("motion", "Emitter moves", kMotions, motion,
                                   "Moves the emitter, to see trails, emission by the metre and inherited velocity."));
    if (Preview.Motion() != ParticlePreviewMotion::Still)
    {
        nodes.push_back(NumberProperty("motion.extent",
                                       Preview.Motion() == ParticlePreviewMotion::Circle ? "Circle radius (m)"
                                                                                         : "Line length (m)",
                                       Preview.MotionExtent(), 0.1, 50.0, 0.1));
        nodes.push_back(NumberProperty("motion.speed", "Emitter speed (m/s)", Preview.MotionSpeed(), 0.0, 200.0, 0.5));
    }
    nodes.push_back(ToggleProperty("ground", "Ground", Shown.Ground,
                                   "The ground under the emitter: a grid, and a physics surface colliding particles "
                                   "strike."));
    nodes.push_back(ToggleProperty("shapes", "Spawn shapes", Shown.Shapes,
                                   "Where each emitter spawns and which way it sends its particles, and the "
                                   "emitter's axes."));
    nodes.push_back(ToggleProperty("bounds", "Bounds", Shown.Bounds, "What the particles cover, as drawn."));
    return nodes;
}

PropertyEditResult ParticlePreviewControls::CommitEdit(std::string_view key, std::string_view value)
{
    if (key == "plays")
    {
        const std::optional<std::size_t> chosen = ParseChoice(value, kPlays);
        if (!chosen)
            return PropertyEditResult::Refused;
        Solo = *chosen == 1;
        return PropertyEditResult::Applied;
    }
    if (key == "space")
    {
        const std::optional<std::size_t> chosen = ParseChoice(value, kSpaces);
        if (!chosen)
            return PropertyEditResult::Refused;
        Preview.SetSpace(*chosen == 1 ? ParticleSimulationSpace::Local : ParticleSimulationSpace::World);
        return PropertyEditResult::Applied;
    }
    if (key == "motion")
    {
        const std::optional<std::size_t> chosen = ParseChoice(value, kMotions);
        if (!chosen)
            return PropertyEditResult::Refused;
        Preview.SetMotion(static_cast<ParticlePreviewMotion>(*chosen), Preview.MotionExtent(), Preview.MotionSpeed());
        return PropertyEditResult::Applied;
    }
    if (key == "loop" || key == "ground" || key == "shapes" || key == "bounds")
    {
        const std::optional<bool> on = ParseToggle(value);
        if (!on)
            return PropertyEditResult::Refused;
        if (key == "loop")
            Preview.SetLoop(*on);
        else
            (key == "ground" ? Shown.Ground : key == "shapes" ? Shown.Shapes : Shown.Bounds) = *on;
        if (key == "ground")
            Preview.SetGround(*on);
        return PropertyEditResult::Applied;
    }
    const std::optional<double> number = ParseNumber(value);
    if (!number)
        return PropertyEditResult::Refused;
    if (key == "speed")
        return Preview.SetSpeed(*number) ? PropertyEditResult::Applied : PropertyEditResult::Refused;
    if (key == "seed")
    {
        if (*number < 1.0 || *number > kLargestSeed)
            return PropertyEditResult::Refused;
        Preview.SetSeed(static_cast<std::uint64_t>(*number));
        return PropertyEditResult::Applied;
    }
    if (key == "motion.extent")
        Preview.SetMotion(Preview.Motion(), static_cast<float>(*number), Preview.MotionSpeed());
    else if (key == "motion.speed")
        Preview.SetMotion(Preview.Motion(), Preview.MotionExtent(), static_cast<float>(*number));
    else
        return PropertyEditResult::Gone;
    return PropertyEditResult::Applied;
}

std::vector<PropertyNode> ParticlePreviewReadout::Nodes() const
{
    if (!Preview.IsOpen())
        return { NoteProperty("readout.problem", "Preview", Preview.Error().empty() ? "nothing to play" : Preview.Error()) };
    const ParticlePreviewTick last = Preview.History().empty() ? ParticlePreviewTick{} : Preview.History().back();
    std::vector<PropertyNode> nodes{
        NoteProperty("readout.time", "Time", std::format("{:.2f} s, tick {}", Preview.Seconds(), Preview.Now())),
        NoteProperty("readout.live", "Live particles", std::format("{}", last.Live)),
        NoteProperty("readout.spawned", "Spawned, expired", std::format("{}, {} this tick", last.Spawned, last.Expired)),
        NoteProperty("readout.simulate", "Simulation", std::format("{:.1f} \xC2\xB5s this tick", last.SimulateMicroseconds)),
    };
    if (last.Refused > 0)
        nodes.push_back(NoteProperty("readout.refused", "Refused", std::format("{} this tick", last.Refused)));
    if (last.RaysCast > 0)
        nodes.push_back(NoteProperty("readout.collision", "Collision",
                                     std::format("{} rays, {} contacts this tick", last.RaysCast, last.Contacts)));
    if (last.LocalCollisionRefused)
        nodes.push_back(NoteProperty("readout.space", "Not played",
                                     "This effect collides, so it plays only in world space."));
    if (last.ContactEffectsUnplayed > 0)
        nodes.push_back(NoteProperty("readout.contact", "Contact effects",
                                     "Not played here: the preview plays only the effect it shows."));
    if (last.ContactMarksNotShown > 0)
        nodes.push_back(NoteProperty("readout.mark", "Contact marks",
                                     "Not shown here: nothing in the preview takes a mark."));
    if (!Preview.Error().empty())
        nodes.push_back(NoteProperty("readout.problem", "Not shown", Preview.Error()));
    return nodes;
}
