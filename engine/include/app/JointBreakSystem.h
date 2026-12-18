#pragma once

class JointBinding;
class ResponsesSystem;
struct PhysicsContext;

// Tells a joint's responses that it broke (docs/physics/rigid-bodies.md, "Authored joints").
class JointBreakSystem
{
public:
    JointBreakSystem(const JointBinding& joints, ResponsesSystem& responses)
        : Joints(joints)
        , Responses(responses)
    {
    }

    void Physics(PhysicsContext& ctx);

private:
    const JointBinding& Joints;
    ResponsesSystem& Responses;
};
