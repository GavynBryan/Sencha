#pragma once

class SystemOrder;

// Where a system stands to the commands responses and graphs run, so that what
// one asks for is applied on that tick. docs/gameplay/responses.md, "When responses run".
void OrderBeforeCommandsAreApplied(SystemOrder& order);
void OrderAfterCommandsAreRun(SystemOrder& order);
