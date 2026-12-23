#pragma once

struct FixedLogicContext;

//=============================================================================
// EffectRestoreSystem
//
// Puts back the lasting effects a loaded entity's AppliedEffects row keeps, on
// the authority, on the entity's first active tick. Runs before attribute
// resolve, so a kept MaxHealth bonus bounds the saved Health it was saved with.
//=============================================================================
class EffectRestoreSystem
{
public:
    void FixedLogic(FixedLogicContext& ctx);
};
