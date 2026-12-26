#include <sencha/testing/UiLayoutTest.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

// `<line>`: the points it names, as wide as its stroke, every edge with a fringe of falling coverage.
namespace
{
class UiLineTest : public UiLayoutTest
{
protected:
    // Draws `line` in a 100px box at the surface's corner, stroked ten pixels wide unless `style` says otherwise.
    std::vector<UiVertex> Draw(std::string_view attributes, std::string_view style = "")
    {
        if (!OpenMarkup("<line id=\"l\" " + std::string(attributes) + "/>",
                        "#l { display: block; position: absolute; left: 0px; top: 0px; width: 100px; height: 100px; "
                        "stroke-color: #ff0000; stroke-width: 10px; " + std::string(style) + " }",
                        RenderExtent{ 200, 200 }).IsValid())
        {
            return {};
        }
        Ui().Update();
        Ui().ExtractRender();
        std::vector<UiVertex> vertices;
        for (const UiDrawFrame& frame : Ui().Frames())
            for (const UiDrawCommand& command : frame.Commands)
                if (command.Geometry)
                    vertices.insert(vertices.end(), command.Geometry->Vertices.begin(),
                                    command.Geometry->Vertices.end());
        return vertices;
    }
};

std::uint8_t Alpha(const UiVertex& vertex)
{
    return vertex.ColorSrgbPremultiplied[3];
}

struct Reach
{
    float Left = 1e9f;
    float Top = 1e9f;
    float Right = -1e9f;
    float Bottom = -1e9f;
};

// How far the vertices at least as opaque as `alpha` reach.
Reach ReachOf(const std::vector<UiVertex>& vertices, std::uint8_t alpha)
{
    Reach reach;
    for (const UiVertex& vertex : vertices)
    {
        if (Alpha(vertex) < alpha)
            continue;
        reach.Left = std::min(reach.Left, vertex.Position.X);
        reach.Top = std::min(reach.Top, vertex.Position.Y);
        reach.Right = std::max(reach.Right, vertex.Position.X);
        reach.Bottom = std::max(reach.Bottom, vertex.Position.Y);
    }
    return reach;
}
} // namespace

TEST_F(UiLineTest, ALineIsAsWideAsItsStrokeAndFadesAcrossItsEdges)
{
    const std::vector<UiVertex> vertices = Draw(R"(points="20,50 80,50")");
    ASSERT_FALSE(vertices.empty()) << "the line drew nothing";
    const Reach opaque = ReachOf(vertices, 255);
    const Reach drawn = ReachOf(vertices, 0);
    EXPECT_NEAR(opaque.Top, 45.5f, 0.01f);
    EXPECT_NEAR(opaque.Bottom, 54.5f, 0.01f);
    EXPECT_NEAR(drawn.Top, 44.5f, 0.01f) << "its edge is not where a hard one would be";
    EXPECT_NEAR(drawn.Bottom, 55.5f, 0.01f);
    EXPECT_NEAR(opaque.Left, 20.5f, 0.01f);
    EXPECT_NEAR(drawn.Right, 80.5f, 0.01f);
}

TEST_F(UiLineTest, PointsCanBeSharesOfTheBox)
{
    const Reach drawn = ReachOf(Draw(R"(unit="box" points="0,0.5 1,0.5")"), 0);
    EXPECT_NEAR(drawn.Left, -0.5f, 0.01f);
    EXPECT_NEAR(drawn.Right, 100.5f, 0.01f);
}

TEST_F(UiLineTest, AHeadEndsItAtItsLastPoint)
{
    const std::vector<UiVertex> vertices = Draw(R"(points="10,50 90,50" head="5")", "stroke-width: 4px;");
    const Reach drawn = ReachOf(vertices, 0);
    EXPECT_NEAR(drawn.Bottom - drawn.Top, 16.0f, 2.0f) << "a head is wider than its line";
    EXPECT_NEAR(ReachOf(vertices, 255).Right, 90.0f, 2.5f) << "the tip is where the line was to end";
}

TEST_F(UiLineTest, ACornerIsPointedAndASpikeIsCutOff)
{
    const std::vector<UiVertex> corner = Draw(R"(points="20,80 80,80 80,20")");
    EXPECT_TRUE(std::ranges::any_of(corner, [](const UiVertex& vertex) {
        return Alpha(vertex) == 255 && std::abs(vertex.Position.X - 84.5f) < 0.01f
            && std::abs(vertex.Position.Y - 84.5f) < 0.01f;
    })) << "the corner is cut off";

    const Reach spike = ReachOf(Draw(R"(points="45,90 50,20 55,90")"), 0);
    EXPECT_GT(spike.Top, 20.0f - 6.0f) << "a plot's spike stands above its own value";
}

TEST_F(UiLineTest, AHairlineIsFainterAndNotNarrowerThanAPixel)
{
    const std::vector<UiVertex> vertices = Draw(R"(points="20,50 80,50")", "stroke-width: 0.5px;");
    std::uint8_t strongest = 0;
    for (const UiVertex& vertex : vertices)
        strongest = std::max(strongest, Alpha(vertex));
    EXPECT_NEAR(strongest, 128, 2);
    const Reach drawn = ReachOf(vertices, 0);
    EXPECT_NEAR(drawn.Bottom - drawn.Top, 2.0f, 0.01f) << "a pixel's fringe on either side of its middle";
}

TEST_F(UiLineTest, ALineThatTurnsBackUnderItsHeadIsDrawn)
{
    const std::vector<UiVertex> vertices = Draw(R"(points="20,50 22,50 15,50" head="4")", "stroke-width: 2px;");
    ASSERT_FALSE(vertices.empty());
    for (const UiVertex& vertex : vertices)
        ASSERT_TRUE(std::isfinite(vertex.Position.X) && std::isfinite(vertex.Position.Y));
    EXPECT_NEAR(ReachOf(vertices, 255).Left, 15.0f, 2.5f);
}

TEST_F(UiLineTest, NothingIsDrawnForOnePointOrNoStroke)
{
    EXPECT_TRUE(Draw(R"(points="20,50")").empty());
    EXPECT_TRUE(Draw(R"(points="20,50 80,50")", "stroke-color: transparent;").empty());
    EXPECT_TRUE(Draw("").empty());
    EXPECT_TRUE(Draw(R"(points="0,0 4,0 0,0" head="5")", "stroke-width: 2px;").empty()) << "its head has no way to point";
}
