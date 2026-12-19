#include <debug/DebugService.h>

DebugService::DebugService(LoggingProvider& logging, const LogHistory& log)
	: Log(logging.GetLogger<DebugService>())
	, History(log)
{
	Log.Info("Debug service ready");
}

DebugService::~DebugService() = default;

void DebugService::Toggle()
{
	if (Opened)
		Close();
	else
		Open();
}

void DebugService::Open()
{
	if (Opened)
		return;

	Opened = true;
	++Openings;
	Log.Debug("Debug opened");
	if (OnOpenChanged)
		OnOpenChanged(Opened);
}

void DebugService::Close()
{
	if (!Opened)
		return;

	Opened = false;
	Log.Debug("Debug closed");
	if (OnOpenChanged)
		OnOpenChanged(Opened);
}
