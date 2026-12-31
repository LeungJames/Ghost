#pragma once

// Unpaused real seconds. Neither combat dilation nor montage play rate drives the handoff.
struct FGhostCounterShiftSettings
{
	static constexpr float Duration = .480f;
	static constexpr float Dissolve = .055f;
	static constexpr float Dispersed = .145f;
	static constexpr float Cross = .46f * Duration;
	static constexpr float Gather = .310f;
	static constexpr float Reveal = .425f;
	static constexpr float WorldRate = .16f;
};
