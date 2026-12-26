#pragma once

#include "ui/UiScreenSlot.h"

#include <math/geometry/2d/Rect2d.h>
#include <render/ui/UiDrawFrame.h>
#include <ui/UiSurface.h>

#include <cstdint>
#include <span>
#include <string>
#include <vector>

class UiService;

// A rectangle marked over the picture, in window pixels, and what it marks.
enum class PictureFrameRole : std::uint8_t
{
    Bounds,
    Selected,
    Hover,
    Caution,
};

struct PictureFrame
{
    Rect2d Rect;
    PictureFrameRole Role = PictureFrameRole::Bounds;
    // Drawn fainter: a box inside another of the same role.
    bool Faint = false;
};

// A point marked on the picture, in window pixels: a joint, a handle.
struct PictureDot
{
    Vec2d Centre = {};
    float Radius = 3.0f;
    bool Selected = false;
    bool OfAngle = false; // a handle that changes an angle and not a length
};

// Words beside a point on the picture, in window pixels.
struct PictureLabel
{
    Vec2d At = {};
    std::string Text;
    // Something is wrong there.
    bool Warns = false;

    bool operator==(const PictureLabel&) const = default;
};
// Of labels that would lie over each other, the last.
[[nodiscard]] std::vector<PictureLabel> LabelsApart(std::span<const PictureLabel> labels);
// A label that would run past the clear area's right ends at its point in place of starting there.
[[nodiscard]] std::vector<PictureLabel> LabelsWithin(std::vector<PictureLabel> labels, const Rect2d& clear);

//=============================================================================
// ContentPicture
// One host image in a workspace's content, placed where the workspace puts it,
// clipped to the content, with frames, dots and labels marked over it. The workspace's
// renderer fills the image at the size it asks for.
//=============================================================================
class ContentPicture
{
public:
    // `imageName` is the host image's name, unique among the application's.
    ContentPicture(UiService& ui, std::string imageName);
    ~ContentPicture();

    ContentPicture(const ContentPicture&) = delete;
    ContentPicture& operator=(const ContentPicture&) = delete;

    void MoveTo(UiSurfaceId content);
    void SetShown(bool shown);
    // Per frame: where the content is, in window pixels, and the picture in it.
    void Place(const Rect2d& content) { Place(content, content); }
    void Place(const Rect2d& content, const Rect2d& picture);
    void Mark(std::span<const PictureFrame> frames);
    void MarkDots(std::span<const PictureDot> dots);
    // Shows LabelsApart of them, within the clear area.
    void MarkLabels(std::vector<PictureLabel> labels, const Rect2d& clear);

    [[nodiscard]] UiHostImageId Image() const { return HostImage; }
    [[nodiscard]] const Rect2d& Placed() const { return Picture; }

private:
    // Opens it and publishes what it shows.
    void Open();
    void Publish();
    void PublishFrames();
    void PublishDots();
    void PublishLabels();

    UiService& Ui;
    std::string Name;
    UiHostImageId HostImage;
    UiScreenSlot Screen;
    Rect2d Content{};
    Rect2d Picture{};
    std::vector<PictureFrame> Frames;
    std::vector<PictureDot> Dots;
    std::vector<PictureLabel> Labels;
    bool Shown = false;
};
