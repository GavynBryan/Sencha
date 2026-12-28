#pragma once

#include <profiling/RenderStats.h>
#include <time/TimingHistory.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

//=============================================================================
// RenderCapture
//
// Bounded ring of per-frame {timing sample, render stats} records, armed by
// render.capture.start and drained by render.capture.write. Ring memory is
// allocated when recording first starts, never at engine startup. Records
// are plain structs buffered during the run; all string and JSON work
// happens only inside the explicit serialize calls. The serialized formats
// are the machine-analysis interface: schema-versioned envelope, stable
// keys, explicit units (_ms, _bytes, _count).
//=============================================================================
class RenderCapture
{
public:
	static constexpr std::size_t kDefaultCapacityFrames = 4096;
	// A longer frame limit grows the ring to keep every frame, up to this.
	static constexpr std::size_t kMaxCapacityFrames = std::size_t{ 1 } << 18;
	// 10: frame slot and acquire waits, the limiter wait, present and frame
	// latency estimates, the locked delta, swapchain image count, presents
	// outstanding and late present wait.
	// 14: linked views (requested, drawn, dropped, target pixels, bytes and
	// residency, queue items, draw calls, composite and flat draws, particles
	// dropped from them), the LinkedViews GPU scope and its extraction CPU scope.
	// 18: decals dropped (decals_dropped_count, and the decal instances' scratch columns).
	// 19: reflections (volumes without a cube, faces drawn and put off), their GPU scope and extraction CPU scope.
	// 20: marks (decal_mark_pieces_count, decal_marks_waiting_count, decal_marks_refused_count, and their CPU scope).
	// 21: marks particles left and were refused (particle_contact_marks_count, particle_contact_marks_refused_count).
	// 22: what surfaces mirror of the screen (the PhaseMirrored GPU scope, and its scratch columns).
	// 23: what polished surfaces mirror of it (the Forward/Polished GPU scope).
	static constexpr std::uint32_t kSchemaVersion = 23;

	struct FrameRecord
	{
		TimingFrameSample Timing;
		RenderStats Stats;
	};

	// Arms recording for up to `frameLimit` appended frames (0 = until the
	// ring wraps its capacity or Stop). Clears previously buffered records.
	void Start(std::size_t frameLimit);
	void Stop() { Recording = false; }
	[[nodiscard]] bool IsRecording() const { return Recording; }

	// Appends one finished frame while recording; disarms itself when the
	// frame limit is reached. Oldest records fall off past capacity.
	void Append(const TimingFrameSample& timing, const RenderStats& stats);

	[[nodiscard]] std::size_t Size() const { return Count; }
	// Advances only on Append; proof that no capture writes happen outside
	// Capture-mode recording.
	[[nodiscard]] std::uint64_t GetVersion() const { return Version; }

	// One metadata name/value pair for the envelope (the write command
	// snapshots the cvar registry through this shape).
	using MetadataPair = std::pair<std::string, std::string>;

	// The machine and build a run was recorded on: device, driver, validation
	// state, build identity. Set once by the composition root, which is what
	// keeps this type free of graphics and build headers. Without it a capture
	// cannot be compared against one from another machine, because nothing in
	// it says which machine it came from.
	void SetEnvironment(std::vector<MetadataPair> environment)
	{
		Environment = std::move(environment);
	}
	[[nodiscard]] const std::vector<MetadataPair>& GetEnvironment() const
	{
		return Environment;
	}

	[[nodiscard]] std::string SerializeJson(
		const std::vector<MetadataPair>& cvarSnapshot) const;
	[[nodiscard]] std::string SerializeCsv() const;

private:
	[[nodiscard]] const FrameRecord& GetChronological(std::size_t index) const;

	std::vector<FrameRecord> Records;
	std::vector<MetadataPair> Environment;
	std::size_t Head = 0;
	std::size_t Count = 0;
	std::size_t RemainingFrames = 0;
	std::uint64_t Version = 0;
	bool Recording = false;
};
