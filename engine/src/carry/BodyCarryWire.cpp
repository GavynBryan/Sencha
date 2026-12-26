#include <carry/BodyCarryWire.h>

#include <net/ReplicationWireContext.h>

void ReplicationCodec<BodyCarry>::ToWire(const ReplicationWireContext& context, const BodyCarry& carry,
                                         BodyCarryWire& wire)
{
    wire.Body = context.Entities != nullptr ? context.WireEntity(ResolvePersistableRef(*context.Entities, carry.Body)) : 0;
}

void ReplicationCodec<BodyCarry>::FromWire(const ReplicationWireContext& context, const BodyCarryWire& wire,
                                           BodyCarry& carry)
{
    carry = BodyCarry{ .Body = { .Entity = context.LocalEntity(wire.Body), .Target = {} } };
}
