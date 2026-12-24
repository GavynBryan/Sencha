#pragma once

class AuthoredEventDispatcher;
class JointBinding;
struct PhysicsContext;

class JointBreakSystem
{
public:
    JointBreakSystem(const JointBinding& joints, AuthoredEventDispatcher& events)
        : Joints(joints)
        , Events(events)
    {
    }

    void Physics(PhysicsContext& ctx);

private:
    const JointBinding& Joints;
    AuthoredEventDispatcher& Events;
};
