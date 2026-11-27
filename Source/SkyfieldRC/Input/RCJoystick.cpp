#include "Input/RCJoystick.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <Windows.h>
#include <mmsystem.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

void FRCJoystick::Rescan()
{
	ActiveId = -1;
#if PLATFORM_WINDOWS
	const UINT Count = joyGetNumDevs();
	for (UINT Id = 0; Id < Count && Id < 16; ++Id)
	{
		JOYINFOEX Info = {};
		Info.dwSize = sizeof(Info);
		Info.dwFlags = JOY_RETURNALL;
		if (joyGetPosEx(Id, &Info) != JOYERR_NOERROR) continue;
		JOYCAPSW Caps = {};
		if (joyGetDevCapsW(Id, &Caps, sizeof(Caps)) != JOYERR_NOERROR) continue;
		ActiveId = static_cast<int32>(Id);
		ActiveName = FString(Caps.szPname);
		ActiveAxes = FMath::Clamp(static_cast<int32>(Caps.wNumAxes), 0, FRCJoystickState::MaxAxes);
		const UINT Mins[FRCJoystickState::MaxAxes] = {Caps.wXmin, Caps.wYmin, Caps.wZmin, Caps.wRmin, Caps.wUmin, Caps.wVmin};
		const UINT Maxs[FRCJoystickState::MaxAxes] = {Caps.wXmax, Caps.wYmax, Caps.wZmax, Caps.wRmax, Caps.wUmax, Caps.wVmax};
		for (int32 i = 0; i < FRCJoystickState::MaxAxes; ++i)
		{
			AxisMin[i] = Mins[i];
			AxisMax[i] = Maxs[i] > Mins[i] ? Maxs[i] : Mins[i] + 65535;
		}
		return;
	}
#endif
}

bool FRCJoystick::ReadDevice(int32 Id, FRCJoystickState& Out)
{
#if PLATFORM_WINDOWS
	JOYINFOEX Info = {};
	Info.dwSize = sizeof(Info);
	Info.dwFlags = JOY_RETURNALL;
	if (joyGetPosEx(static_cast<UINT>(Id), &Info) != JOYERR_NOERROR) return false;
	const DWORD Raw[FRCJoystickState::MaxAxes] = {Info.dwXpos, Info.dwYpos, Info.dwZpos, Info.dwRpos, Info.dwUpos, Info.dwVpos};
	for (int32 i = 0; i < FRCJoystickState::MaxAxes; ++i)
	{
		const double Range = static_cast<double>(AxisMax[i] - AxisMin[i]);
		const double T = (static_cast<double>(Raw[i]) - static_cast<double>(AxisMin[i])) / Range;
		Out.Axes[i] = static_cast<float>(FMath::Clamp(T * 2.0 - 1.0, -1.0, 1.0));
	}
	Out.Buttons = static_cast<uint32>(Info.dwButtons);
	return true;
#else
	return false;
#endif
}

void FRCJoystick::Poll(double Now, FRCJoystickState& Out)
{
	if (ActiveId < 0 && Now >= NextScan)
	{
		Rescan();
		NextScan = Now + 2.0;
	}
	Out.bConnected = false;
	if (ActiveId < 0) return;
	if (!ReadDevice(ActiveId, Out))
	{
		// unplugged: look again shortly
		ActiveId = -1;
		NextScan = Now + 1.0;
		return;
	}
	Out.bConnected = true;
	Out.DeviceId = ActiveId;
	Out.NumAxes = ActiveAxes;
	Out.Name = ActiveName;
}
