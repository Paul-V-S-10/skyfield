// Skyfield RC - USB joystick reader (RC transmitters in joystick mode,
// gamepads) using the Windows multimedia joystick API. Needs no per-device
// setup, unlike Unreal's RawInput plugin.
#pragma once

#include "CoreMinimal.h"

struct FRCJoystickState
{
	static constexpr int32 MaxAxes = 6;
	bool bConnected = false;
	int32 DeviceId = -1;
	int32 NumAxes = 0;
	/** -1..1 (X, Y, Z, R, U, V) */
	float Axes[MaxAxes] = {0, 0, 0, 0, 0, 0};
	uint32 Buttons = 0;
	FString Name;
};

class FRCJoystick
{
public:
	/** Reads the active device; rescans for a connected one every couple of seconds. */
	void Poll(double Now, FRCJoystickState& Out);

private:
	bool ReadDevice(int32 Id, FRCJoystickState& Out);
	void Rescan();

	int32 ActiveId = -1;
	double NextScan = 0;
	FString ActiveName;
	int32 ActiveAxes = 0;
	uint32 AxisMin[FRCJoystickState::MaxAxes] = {};
	uint32 AxisMax[FRCJoystickState::MaxAxes] = {};
};
