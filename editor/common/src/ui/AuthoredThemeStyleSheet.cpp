#include "AuthoredThemeStyleSheet.h"

#include "EditorTheme.h"
#include "EditorThemeFile.h"
#include "EditorUiStyle.h"

#include <string>

namespace
{
// The vocabulary authored documents style themselves through.
//
// Small on purpose, and named for the role rather than the colour, so a theme
// can move a role without every document following it. Adding one is a claim
// that a surface needs a distinction the editor's palette already draws and
// these rules do not -- which is a real reason, and rarer than it sounds.
struct Rule
{
    const char* Selector;
    // Built per call, because the palette entries these read are overwritten in
    // place when a theme loads.
    std::string (*Declarations)();
};

[[nodiscard]] std::string Hex(const Vec4& color)
{
    return ThemeColorHex(color);
}

[[nodiscard]] std::string Color(const Vec4& color)
{
    return "color: " + Hex(color) + ";";
}

[[nodiscard]] std::string Fill(const Vec4& color)
{
    return "background-color: " + Hex(color) + ";";
}

[[nodiscard]] std::string Edge(const Vec4& color)
{
    // border-color, never border: a width is geometry, and the document owns
    // its own. A theme that set widths would relayout documents on a switch.
    return "border-color: " + Hex(color) + ";";
}

// A vector shape's paint: `<sector>` takes these rather than a box's.
[[nodiscard]] std::string ShapeFill(const Vec4& color)
{
    return "fill-color: " + Hex(color) + ";";
}

[[nodiscard]] std::string ShapeStroke(const Vec4& color)
{
    return "stroke-color: " + Hex(color) + ";";
}

[[nodiscard]] std::string Tint(const Vec4& color)
{
    // White art takes the role's colour; the art's own shading survives.
    return "image-color: " + Hex(color) + ";";
}

constexpr Rule kRules[] = {
    { "body", [] { return Color(EditorUi::TextPrimary); } },

    // A panel, dialog or popover: the ground an authored surface sits on.
    { ".theme-surface", [] { return Fill(EditorUi::PanelBg) + Edge(EditorUi::Border); } },
    // The bar across the top of one, and the text in it.
    { ".theme-header", [] { return Fill(EditorUi::HeaderBg) + Edge(EditorUi::Border); } },
    { ".theme-title", [] { return Color(EditorUi::Accent); } },
    // The bar across the bottom: status, counts, the last thing that happened.
    { ".theme-footer", [] { return Fill(EditorUi::WindowBg) + Color(EditorUi::TextDim); } },

    // What a modal puts between itself and the editor. Alpha is part of the
    // colour, so a theme decides how much of the editor shows through.
    { ".theme-scrim", [] { return Fill(EditorUi::WithAlpha(EditorUi::ChassisBg, 0.63f)); } },

    // An editable well, and what focus does to it.
    { ".theme-field", [] {
         return Fill(EditorUi::FrameBg) + Edge(EditorUi::Border) + Color(EditorUi::TextPrimary);
     } },
    { ".theme-field:hover", [] { return Fill(EditorUi::FrameBgHovered); } },
    { ".theme-field:focus", [] { return Fill(EditorUi::FrameBgActive) + Edge(EditorUi::Accent); } },

    // The same inset ground without the hover and focus: a list, a scroll
    // surface, a read-out. Separate from a field because lighting a whole list
    // when the pointer crosses it says something untrue about what is clickable.
    { ".theme-well", [] { return Fill(EditorUi::FrameBg) + Edge(EditorUi::Border); } },
    // The edge around a view, and around the one being edited.
    { ".theme-frame", [] { return Edge(EditorUi::Border); } },
    { ".theme-frame.active", [] { return Edge(EditorUi::SelectedOutline); } },
    // What the pointer is over, and a boundary to keep clear of.
    { ".theme-frame.hover", [] { return Edge(EditorUi::Accent); } },
    { ".theme-frame.caution", [] { return Edge(EditorUi::Warning); } },
    // A point marked on a picture, and the one picked.
    { ".theme-dot", [] { return ShapeFill(EditorUi::Accent); } },
    // A handle on an angle, in the colour of the fans and cones such angles are drawn as.
    { ".theme-dot.angle", [] { return ShapeFill(EditorUi::Angle) + ShapeStroke(EditorUi::TextPrimary); } },
    { ".theme-dot.selected", [] { return ShapeFill(EditorUi::SelectedOutline); } },
    // A clock's playhead and the marks along it: cosmetic, gameplay, picked.
    { ".theme-playhead", [] { return Fill(EditorUi::SelectedOutline); } },
    { ".theme-mark", [] { return ShapeFill(EditorUi::TextDim); } },
    { ".theme-mark.gameplay", [] { return ShapeFill(EditorUi::Warning); } },
    { ".theme-mark.selected", [] {
         return ShapeFill(EditorUi::SelectedOutline) + ShapeStroke(EditorUi::TextPrimary);
     } },
    // A value plotted as a line.
    { ".theme-plot", [] { return ShapeStroke(EditorUi::Accent); } },
    // A stretch along a clock's lane, and the one picked.
    { ".theme-span", [] {
         return Fill(EditorUi::ButtonBg) + Edge(EditorUi::Border) + Color(EditorUi::TextPrimary);
     } },
    { ".theme-span.selected", [] { return Fill(EditorUi::Selected) + Edge(EditorUi::SelectedOutline); } },
    { ".theme-marquee", [] { return Fill(EditorUi::WithAlpha(EditorUi::Accent, 0.16f)) + Edge(EditorUi::AccentHover); } },

    // A bare clickable glyph -- a close cross, a disclosure arrow. No plate
    // behind it until the pointer is on it.
    { ".theme-icon", [] { return Color(EditorUi::TextDim); } },
    { ".theme-icon:hover",
      [] { return Color(EditorUi::TextPrimary) + Fill(EditorUi::ButtonHovered); } },

    // How far a bounded number is between its bounds, behind its value; and a
    // vector's axes in the gizmo's colours.
    { ".theme-fill", [] { return Fill(EditorUi::AccentDim); } },
    { ".theme-axis-0", [] { return Fill(EditorTheme::AxisX) + Color(EditorUi::ChassisBg); } },
    { ".theme-axis-1", [] { return Fill(EditorTheme::AxisY) + Color(EditorUi::ChassisBg); } },
    { ".theme-axis-2", [] { return Fill(EditorTheme::AxisZ) + Color(EditorUi::ChassisBg); } },
    { ".theme-axis-3", [] { return Fill(EditorUi::TextDim) + Color(EditorUi::ChassisBg); } },

    // The cross that takes something away: quiet at rest, unmistakable under
    // the pointer.
    { ".theme-remove", [] { return Color(EditorUi::TextDim); } },
    { ".theme-remove:hover", [] { return Color(EditorUi::TextPrimary) + Fill(EditorUi::Danger); } },

    { ".theme-button", [] {
         return Fill(EditorUi::ButtonBg) + Edge(EditorUi::Border) + Color(EditorUi::TextPrimary);
     } },
    { ".theme-button:hover", [] { return Fill(EditorUi::ButtonHovered) + Edge(EditorUi::Accent); } },
    { ".theme-button.disabled", [] { return Fill(EditorUi::WindowBg) + Color(EditorUi::TextDim); } },

    // A row in a list: the inspector's fields, a profile list, a result set.
    // Selection is amber and hover is not, which is the rule the shell follows.
    { ".theme-row:hover", [] { return Fill(EditorUi::FrameBgHovered); } },
    { ".theme-row.selected", [] { return Fill(EditorUi::Selected) + Color(EditorUi::TextPrimary); } },
    { ".theme-row.disabled", [] { return Color(EditorUi::Mix(EditorUi::TextDim, EditorUi::PanelBg, 0.25f)); } },
    // A property brought forward to be looked at: a problem's field.
    { ".theme-focused", [] { return Edge(EditorUi::SelectedOutline); } },

    // Text roles. Dim is secondary information; muted is a value shown but not
    // offered; accent is the thing being read out.
    { ".theme-dim", [] { return Color(EditorUi::TextDim); } },
    { ".theme-muted", [] { return Color(EditorUi::Mix(EditorUi::TextDim, EditorUi::PanelBg, 0.25f)); } },
    { ".theme-accent", [] { return Color(EditorUi::Accent); } },
    { ".theme-warning", [] { return Color(EditorUi::Warning); } },
    { ".theme-danger", [] { return Color(EditorUi::Danger); } },

    // The machine the editor is built as: the rail along the top, the plates
    // instruments are mounted on, the keys pressed on them, the readouts that
    // report and the lamps that signal. Colours only, like everything here.
    { ".theme-rail", [] { return Fill(EditorUi::Mix(EditorUi::MetalBase, EditorUi::ChassisBg, 0.45f)) + Edge(EditorUi::MetalHighlight); } },
    { ".theme-plate", [] { return Fill(EditorUi::MetalBase) + Edge(EditorUi::MetalHighlight); } },
    { ".theme-key", [] { return Fill(EditorUi::ButtonBg) + Edge(EditorUi::MetalHighlight) + Color(EditorUi::TextPrimary); } },
    { ".theme-key:hover", [] { return Fill(EditorUi::ButtonHovered) + Edge(EditorUi::ControlHover); } },
    { ".theme-key.lit", [] { return Fill(EditorUi::Selected) + Edge(EditorUi::SelectedOutline) + Color(EditorUi::SelectedOutline); } },
    { ".theme-key.disabled", [] { return Fill(EditorUi::WindowBg) + Edge(EditorUi::Border) + Color(EditorUi::TextDim); } },
    { ".theme-key.destructive", [] { return Color(EditorUi::Danger); } },
    { ".theme-readout", [] { return Fill(EditorUi::ChassisBg) + Edge(EditorUi::Border) + Color(EditorUi::Accent); } },
    { ".theme-readout.warn", [] { return Color(EditorUi::Warning); } },
    { ".theme-art", [] { return Tint(EditorUi::MetalHighlight); } },

    // A radial menu, machined: the plate the petals are set into, the rim
    // closing a ring, the petal a release would choose, the in-effect mark, the
    // thin accent along the rim, and the recessed glyph wells. Its shapes are
    // `<sector>`s, painted by fill and stroke; a map's lines are `<line>`s, by stroke.
    { ".theme-wheel-plate", [] { return ShapeFill(EditorUi::MetalShadow); } },
    { ".theme-wheel-rim", [] { return ShapeFill(EditorUi::MetalBase); } },
    { ".theme-wheel-petal", [] { return ShapeFill(EditorUi::FrameBg); } },
    { ".theme-wheel-hot", [] { return ShapeFill(EditorUi::Selected) + ShapeStroke(EditorUi::SelectedOutline); } },
    { ".theme-wheel-mark", [] { return ShapeFill(EditorUi::SelectedOutline); } },
    { ".theme-wheel-detail", [] { return ShapeFill(EditorUi::Accent); } },
    { ".theme-wheel-hub", [] { return ShapeFill(EditorUi::ChassisBg); } },
    { ".theme-wheel-well", [] {
         return ShapeFill(EditorUi::ChassisBg) + ShapeStroke(EditorUi::MetalHighlight) + Color(EditorUi::Accent);
     } },
    { ".theme-wheel-well .icon", [] { return Tint(EditorUi::Accent); } },
    { ".theme-wheel-well.active", [] { return Color(EditorUi::SelectedOutline); } },
    { ".theme-wheel-well.active .icon", [] { return Tint(EditorUi::SelectedOutline); } },
    { ".theme-wheel-well.lit", [] {
         return ShapeFill(EditorUi::Darken(EditorUi::Selected, 0.35f)) + ShapeStroke(EditorUi::SelectedOutline)
                + Color(EditorUi::Lighten(EditorUi::SelectedOutline, 0.35f));
     } },
    { ".theme-wheel-well.lit .icon", [] { return Tint(EditorUi::Lighten(EditorUi::SelectedOutline, 0.35f)); } },
    // A map: a dimmed ground over the content, plates with text on them, and lines between them.
    { ".theme-map-ground", [] { return Fill(EditorUi::WithAlpha(EditorUi::ChassisBg, 0.92f)); } },
    { ".theme-map-plate", [] { return Fill(EditorUi::MetalBase) + Edge(EditorUi::MetalHighlight); } },
    { ".theme-map-plate.quiet", [] { return Fill(EditorUi::PanelBg); } },
    { ".theme-map-plate.hot", [] { return Fill(EditorUi::FrameBgHovered) + Edge(EditorUi::TextPrimary); } },
    { ".theme-map-plate.live", [] { return Edge(EditorUi::Accent); } },
    { ".theme-map-plate.warned", [] { return Edge(EditorUi::Warning); } },
    { ".theme-map-plate.failed", [] { return Edge(EditorUi::Danger); } },
    { ".theme-map-plate.lit", [] { return Fill(EditorUi::FrameBgActive) + Edge(EditorUi::SelectedOutline); } },
    { ".theme-map-title, .theme-map-text, .theme-map-outlet, .theme-map-label", [] { return Color(EditorUi::TextPrimary); } },
    { ".theme-map-title.quiet, .theme-map-text.quiet, .theme-map-label.quiet", [] { return Color(EditorUi::TextDim); } },
    { ".theme-map-title.live, .theme-map-text.live, .theme-map-label.live", [] { return Color(EditorUi::Accent); } },
    { ".theme-map-title.warned, .theme-map-text.warned, .theme-map-label.warned", [] { return Color(EditorUi::Warning); } },
    { ".theme-map-title.failed, .theme-map-text.failed, .theme-map-label.failed", [] { return Color(EditorUi::Danger); } },
    { ".theme-map-label.lit", [] { return Color(EditorUi::SelectedOutline); } },
    { ".theme-map-label .words", [] { return Fill(EditorUi::ChassisBg); } },
    { ".theme-map-line", [] { return ShapeStroke(EditorUi::Lighten(EditorUi::MetalHighlight, 0.25f)); } },
    { ".theme-map-line.quiet", [] { return ShapeStroke(EditorUi::MetalHighlight); } },
    { ".theme-map-line.live", [] { return ShapeStroke(EditorUi::Accent); } },
    { ".theme-map-line.warned", [] { return ShapeStroke(EditorUi::Warning); } },
    { ".theme-map-line.failed", [] { return ShapeStroke(EditorUi::Danger); } },
    { ".theme-map-line.lit", [] { return ShapeStroke(EditorUi::SelectedOutline); } },
    { ".theme-map-dot", [] { return Fill(EditorUi::Lighten(EditorUi::MetalHighlight, 0.25f)); } },
    { ".theme-map-dot.live", [] { return Fill(EditorUi::SelectedOutline); } },
    { ".theme-map-marquee", [] { return Fill(EditorUi::WithAlpha(EditorUi::Accent, 0.12f)) + Edge(EditorUi::Accent); } },
    { ".theme-wheel-word", [] { return Color(EditorUi::TextPrimary); } },
    { ".theme-wheel-word.active", [] { return Color(EditorUi::SelectedOutline); } },
    { ".theme-wheel-word.lit", [] { return Color(EditorUi::Lighten(EditorUi::SelectedOutline, 0.35f)); } },
    { ".theme-wheel-readout", [] { return Color(EditorUi::TextDim); } },
    { ".theme-wheel-readout.first", [] { return Color(EditorUi::Accent); } },
    // One part of a readout that opens something: a seam between parts, lit
    // while its popover is open.
    { ".theme-segment", [] { return Edge(EditorUi::Border); } },
    { ".theme-segment:hover", [] { return Fill(EditorUi::FrameBgHovered); } },
    { ".theme-segment.lit", [] { return Fill(EditorUi::Selected) + Color(EditorUi::SelectedOutline); } },
    // A slider's and a drop-down's parts, which a document styles by element.
    { "slidertrack", [] { return Fill(EditorUi::FrameBg); } },
    { "sliderprogress", [] { return Fill(EditorUi::AccentDim); } },
    { "sliderbar", [] { return Fill(EditorUi::Accent); } },
    { "sliderbar:hover, sliderbar:active", [] { return Fill(EditorUi::AccentHover); } },
    { "selectbox", [] { return Fill(EditorUi::FrameBg) + Edge(EditorUi::Accent); } },
    { "selectbox option:hover", [] { return Fill(EditorUi::FrameBgHovered); } },
    { "selectbox option:checked", [] { return Fill(EditorUi::Selected) + Color(EditorUi::TextPrimary); } },
    { ".theme-lamp", [] { return Fill(EditorUi::Mix(EditorUi::MetalBase, EditorUi::ChassisBg, 0.5f)) + Edge(EditorUi::MetalShadow); } },
    { ".theme-lamp.on", [] { return Fill(EditorUi::Accent); } },
    { ".theme-lamp.lit", [] { return Fill(EditorUi::SelectedOutline); } },
    { ".theme-lamp.warn", [] { return Fill(EditorUi::Warning); } },
    { ".theme-lamp.fault", [] { return Fill(EditorUi::Danger); } },

    // Scrollbars are element types rather than classes, so every scrolling
    // authored surface gets these without asking.
    { "scrollbarvertical, scrollbarhorizontal", [] { return Fill(EditorUi::WindowBg); } },
    { "scrollbarvertical sliderbar, scrollbarhorizontal sliderbar",
      [] { return Fill(EditorUi::MetalBase); } },
    { "scrollbarvertical sliderbar:hover, scrollbarhorizontal sliderbar:hover",
      [] { return Fill(EditorUi::MetalHighlight); } },
};
} // namespace

std::string BuildAuthoredThemeStyleSheet()
{
    std::string out =
        "/* Generated from the active editor theme. Colours only: an authored\n"
        "   document owns its own structure, so nothing here sets a size, a\n"
        "   width or a position. Edit the theme, not this. */\n";
    for (const Rule& rule : kRules)
    {
        out += rule.Selector;
        out += " { ";
        out += rule.Declarations();
        out += " }\n";
    }
    return out;
}
