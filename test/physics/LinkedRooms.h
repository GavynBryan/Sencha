#pragma once

// A room and a hall joined by one link, each end set flat on a wall, floor or slope of its own,
// anywhere in the world and facing any way.

#include "../support/FarPlaces.h"
#include "LinkCrossingHost.h"

#include <movement/LinkCrossingLog.h>

namespace LinkCrossingTest
{
    struct LinkedRooms : LinkCrossingHost
    {
        static constexpr float kMouth = 1.5f;

        // The hall's opening stands 40 m along x from `hallAt`.
        LinkedRooms(const far_places::Facing& facing, const Vec3d& roomAt, const Vec3d& hallAt,
                    std::uint32_t directions = DockDirectionBoth)
            : Faces(facing)
            , RoomDoor(roomAt)
            , HallDoor(hallAt + Vec3d(40.0f, 0.0f, 0.0f))
        {
            AddSlabBehind(RoomDoor, Faces.Room);
            AddSlabBehind(HallDoor, Faces.Hall);
            const Vec2d mouth{ kMouth, kMouth };
            Import(kRoom, ApertureFacing(kRoomAperture, RoomDoor, Faces.Room, mouth));
            Import(kHall, ApertureFacing(kHallAperture, HallDoor, Faces.Hall, mouth));
            WorldLink link = LinkBetween(kDoor, kRoom, kRoomAperture, kHall, kHallAperture);
            link.Directions = directions;
            link.MinimumExitRise = 0.0f;
            Author(link);
            Movers.RecordSweeps(true);
        }

        // A second opening `ahead` metres in front of the hall's and facing it, standing free.
        void AddWindowFacingTheHallDoor(float ahead)
        {
            const Vec2d mouth{ kMouth, kMouth };
            Import(kAlcove, ApertureFacing(kAlcoveAperture, InTheHall(Vec3d(0.0f, 0.0f, -ahead)),
                                           Faces.Hall * Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(180.0f)), mouth));
            Import(kAnnex, ApertureFacing(kAnnexAperture, HallDoor + Vec3d(40.0f, 0.0f, 0.0f), Quatf::Identity(), mouth));
            Author(LinkBetween(kWindow, kAlcove, kAlcoveAperture, kAnnex, kAnnexAperture));
        }

        void AddSlabBehind(const Vec3d& at, const Quatf& facing)
        {
            constexpr float halfThickness = 0.25f;
            AddSolidBox(at + facing.RotateVector(Vec3d::Backward()) * halfThickness, Vec3d(6.0f, 6.0f, halfThickness),
                        facing);
        }

        void AddSolidBox(const Vec3d& centre, const Vec3d& half, const Quatf& facing)
        {
            BodyDesc box;
            box.Shape = CollisionShape::MakeBox(half);
            box.Position = centre;
            box.Rotation = facing;
            box.Layer = CollisionLayer::Static;
            (void)Physics.AddBody(box);
        }

        // Places and directions in a door's own axes: right, up, and back behind its plane.
        Vec3d InTheRoom(const Vec3d& local) const { return RoomDoor + Faces.Room.RotateVector(local); }
        Vec3d InTheHall(const Vec3d& local) const { return HallDoor + Faces.Hall.RotateVector(local); }

        const ResolvedLink& Door() { return *Runtime.Entities().GetResource<ResolvedLinks>().Find(kDoor); }
        std::uint32_t Crossings(EntityId character) { return RelocationSerialOf(Runtime.Entities(), character); }
        const LinkTraversalStats& Stats() { return EnsureLinkCrossings(Runtime.Entities()).Stats; }

        far_places::Facing Faces;
        Vec3d RoomDoor;
        Vec3d HallDoor;

    private:
        void Author(const WorldLink& link)
        {
            EntityBuildPackage links;
            EXPECT_TRUE(links.AddComponent<WorldLink>(links.CreateEntity(), link));
            ImportLinks(links);
        }
    };
}
