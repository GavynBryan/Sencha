#pragma once

class JointBinding;
class ResponsesSystem;
struct PhysicsContext;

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
