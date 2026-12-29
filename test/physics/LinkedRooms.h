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
        static constexpr float kOpeningHalfExtent = 1.5f;

        LinkedRooms(const far_places::Facing& facing, const Vec3d& roomDoor, const Vec3d& hallDoor,
                    std::uint32_t directions = DockDirectionBoth, LinkGravity gravity = LinkGravity::Preserved)
            : Faces(facing)
            , RoomDoor(roomDoor)
            , HallDoor(hallDoor)
        {
            AddSlabBehind(RoomDoor, Faces.RoomRotation);
            AddSlabBehind(HallDoor, Faces.HallRotation);
            const Vec2d openingHalfExtents{ kOpeningHalfExtent, kOpeningHalfExtent };
            Import(kRoom, ApertureFacing(kRoomAperture, RoomDoor, Faces.RoomRotation, openingHalfExtents));
            Import(kHall, ApertureFacing(kHallAperture, HallDoor, Faces.HallRotation, openingHalfExtents));
            WorldLink link = LinkBetween(kDoor, kRoom, kRoomAperture, kHall, kHallAperture);
            link.Directions = directions;
            link.MinimumExitRise = 0.0f;
            link.Gravity = gravity;
            Author(link);
            Movers.RecordSweeps(true);
        }

        // A second opening `ahead` metres in front of the hall's and facing it, standing free.
        void AddWindowFacingTheHallDoor(float ahead)
        {
            const Vec2d openingHalfExtents{ kOpeningHalfExtent, kOpeningHalfExtent };
            Import(kAlcove, ApertureFacing(kAlcoveAperture, InTheHall(Vec3d(0.0f, 0.0f, -ahead)),
                                           Faces.HallRotation * Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(180.0f)),
                                           openingHalfExtents));
            Import(kAnnex,
                   ApertureFacing(kAnnexAperture, far_places::HallDoorBeside(HallDoor), Quatf::Identity(), openingHalfExtents));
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
        Vec3d InTheRoom(const Vec3d& local) const { return RoomDoor + Faces.RoomRotation.RotateVector(local); }
        Vec3d InTheHall(const Vec3d& local) const { return HallDoor + Faces.HallRotation.RotateVector(local); }

        const ResolvedLink& Door() { return *Runtime.Entities().GetResource<ResolvedLinks>().Find(kDoor); }
        std::uint32_t Crossings(EntityId character) { return RelocationSerialOf(Runtime.Entities(), character); }
        std::uint64_t Crossed() const { return Traversal.BodyStats().Crossed; } // by dynamic bodies
        const LinkTraversalStats& Stats() { return EnsureLinkCrossings(Runtime.Entities()).Stats; }

        far_places::Facing Faces;
        Vec3d RoomDoor;
        Vec3d HallDoor;

    private:
        void Author(const WorldLink& link)
        {
            AuthorLink(link);
            Resolve();
        }
    };
}
