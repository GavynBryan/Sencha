// CharacterMover taking a step no higher than its StepHeight, off floors as a level's mesh has them.

#include <gtest/gtest.h>

#include <math/Angle.h>
#include <physics/CharacterMover.h>
#include <physics/CollisionShapeCache.h>
#include <physics/PhysicsWorld.h>

#include <algorithm>
#include <cmath>
#include <vector>

namespace
{
constexpr float kDt = 1.0f / 60.0f;
constexpr float kGravity = 9.81f;
constexpr float kHalfHeight = 0.9f;
constexpr float kReach = 40.0f;

class LevelMesh
{
public:
    void Quad(const Vec3d& a, const Vec3d& b, const Vec3d& c, const Vec3d& d)
    {
        Triangles.insert(Triangles.end(), { a, b, c, a, c, d });
    }

    void Level(float from, float to, float height)
    {
        Quad(Vec3d(from, height, -kReach), Vec3d(from, height, kReach), Vec3d(to, height, kReach),
             Vec3d(to, height, -kReach));
    }

    // Faces -X.
    void Riser(float x, float bottom, float top)
    {
        Quad(Vec3d(x, bottom, -kReach), Vec3d(x, bottom, kReach), Vec3d(x, top, kReach), Vec3d(x, top, -kReach));
    }

    // Faces -X and up.
    void Slope(float fromX, float fromY, float toX, float toY)
    {
        Quad(Vec3d(fromX, fromY, -kReach), Vec3d(fromX, fromY, kReach), Vec3d(toX, toY, kReach),
             Vec3d(toX, toY, -kReach));
    }

    // Faces -Z.
    void Wall(float z)
    {
        Quad(Vec3d(-kReach, -1.0f, z), Vec3d(-kReach, 4.0f, z), Vec3d(kReach, 4.0f, z), Vec3d(kReach, -1.0f, z));
    }

    std::vector<Vec3d> Triangles;
};

struct Nosing
{
    float Run = 0.0f;
    float Drop = 0.0f;
};

// A floor to x = 1 and `count` steps up from there, each with a bevel of `nosing` between its riser and tread.
LevelMesh Steps(int count, float rise, Nosing nosing = {})
{
    constexpr float tread = 0.4f;
    LevelMesh mesh;
    mesh.Level(-kReach, 1.0f, 0.0f);
    for (int step = 0; step < count; ++step)
    {
        const float x = 1.0f + tread * static_cast<float>(step);
        const float bottom = rise * static_cast<float>(step);
        const float top = bottom + rise;
        mesh.Riser(x, bottom, top - nosing.Drop);
        if (nosing.Run > 0.0f)
            mesh.Slope(x, top - nosing.Drop, x + nosing.Run, top);
        mesh.Level(x + nosing.Run, step + 1 < count ? x + tread : kReach, top);
    }
    return mesh;
}

struct Walk
{
    Vec3d Start{ 0.0f, 0.95f, 0.0f };
    float DegreesOffTheRiser = 0.0f;
    float Speed = 2.0f;
};

struct Pose
{
    Vec3d Position;
    float Rising = 0.0f;
    CharacterSupportKind Support = CharacterSupportKind::None;
};

// One character walking `walk` over `mesh`, which sits in the world as `placed`; positions are in the world's frame.
class Walker
{
public:
    Walker(const LevelMesh& mesh, const Quatf& placed, const Walk& walk)
        : Placed(placed)
        , Mover(World, CharacterMoverConfig{}, placed.RotateVector(walk.Start))
    {
        World.SetShapeCache(&Shapes);
        BodyDesc level;
        level.MeshShape = Shapes.BuildMesh(mesh.Triangles).Shape;
        level.Rotation = placed;
        level.Motion = BodyMotion::Static;
        level.Layer = CollisionLayer::Static;
        (void)World.AddBody(level);

        const float angle = ToRadians(walk.DegreesOffTheRiser);
        Along = placed.RotateVector(Vec3d(std::cos(angle), 0.0f, std::sin(angle)) * walk.Speed);
        Along.Y = 0.0f;
        Last.Position = Mover.GetPosition();
    }

    const Pose& Tick()
    {
        if (Last.Support == CharacterSupportKind::Stable)
            Last.Rising = std::max(Last.Rising, 0.0f);
        Last.Rising -= kGravity * kDt;
        CharacterMoveRequest request(Vec3d(0.0f, -kGravity, 0.0f), Vec3d::Up());
        request.Velocity = Along + Vec3d(0.0f, Last.Rising, 0.0f);
        request.DeltaSeconds = kDt;
        const CharacterMoveResult moved = Mover.Move(request);
        Last = Pose{ moved.Position, moved.Velocity.Y, moved.Support.Kind };
        return Last;
    }

    // As a prediction correction does: where the character was, and what locomotion carried with it.
    void Restore(const Pose& pose)
    {
        Mover.SetPosition(pose.Position);
        Last = pose;
    }

    [[nodiscard]] float HeightAboveFirstFloor() const { return Placed.Conjugate().RotateVector(Last.Position).Y; }

private:
    Quatf Placed;
    CollisionShapeCache Shapes;
    PhysicsWorld World;
    CharacterMover Mover;
    Vec3d Along;
    Pose Last;
};

// Whether it stands `height` above the first floor at some tick of five seconds, all measured in the mesh's own frame.
bool GetsUp(const LevelMesh& mesh, const Quatf& placed, const Walk& walk, float height)
{
    Walker walker(mesh, placed, walk);
    for (int tick = 0; tick < 300; ++tick)
        if (walker.Tick().Support == CharacterSupportKind::Stable
            && walker.HeightAboveFirstFloor() > kHalfHeight + height - 0.02f)
            return true;
    return false;
}
} // namespace

// A floor off level by a hair leans some way, and that is no way to look for the step.
TEST(CharacterStepUp, AFloorThatIsNotQuiteLevelKeepsNobodyAtTheFootOfAStair)
{
    constexpr float rise = 0.34f;
    constexpr int count = 3;
    const LevelMesh stair = Steps(count, rise);
    for (const float lean : { 0.0f, 1.0e-6f, 1.0e-2f, 0.1f })
    {
        int notUp = 0;
        for (int towards = 0; towards < 360; towards += 5)
        {
            const float at = ToRadians(static_cast<float>(towards));
            const Quatf placed = Quatf::FromAxisAngle(Vec3d(std::cos(at), 0.0f, std::sin(at)), lean);
            notUp += GetsUp(stair, placed, Walk{}, rise * static_cast<float>(count)) ? 0 : 1;
        }
        EXPECT_EQ(notUp, 0) << "of 72 ways to lean by " << lean << " radians";
    }
}

// Between a wall and a low step, the step's edge says where to look: the way it walks runs along the riser.
TEST(CharacterStepUp, AStepBesideAWallIsTakenAlongTheWall)
{
    for (const float rise : { 0.2f, 0.25f, 0.3f })
    {
        LevelMesh mesh = Steps(1, rise);
        mesh.Wall(0.35f);
        int notUp = 0;
        for (int heading = 0; heading < 360; heading += 15)
            notUp += GetsUp(mesh, Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(static_cast<float>(heading))),
                            Walk{ .Start = Vec3d(0.6f, 0.95f, 0.0f), .DegreesOffTheRiser = 70.0f, .Speed = 4.0f }, rise)
                ? 0
                : 1;
        EXPECT_EQ(notUp, 0) << "of 24 headings, a step of " << rise << " m";
    }
}

// A bevel's top edge can touch the capsule's side, above where the backend counts a contact into the ground's
// normal; that edge says nothing of where the step is.
TEST(CharacterStepUp, ABevelledNosingAgainstTheSideOfTheCapsuleKeepsNobodyAtTheFootOfAStair)
{
    constexpr float rise = 0.34f;
    const LevelMesh stair = Steps(2, rise, Nosing{ .Run = 0.03f, .Drop = 0.04f });
    for (const float heading : { 25.0f, 30.0f })
    {
        int notUp = 0;
        for (int towards = 0; towards < 360; towards += 5)
        {
            const float at = ToRadians(static_cast<float>(towards));
            const Quatf placed = Quatf::FromAxisAngle(Vec3d(std::cos(at), 0.0f, std::sin(at)), 1.0e-6f);
            notUp += GetsUp(stair, placed, Walk{ .DegreesOffTheRiser = heading }, rise * 2) ? 0 : 1;
        }
        EXPECT_EQ(notUp, 0) << "of 72 ways to lean, walking " << heading << " degrees off the riser";
    }
}
