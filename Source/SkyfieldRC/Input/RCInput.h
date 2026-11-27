// Skyfield RC - transmitter / joystick / keyboard input with calibration,
// channel detection, rates and expo. Port of the web version's input.ts.
#pragma once

#include "CoreMinimal.h"
#include "Input/RCJoystick.h"
#include "Input/RCPhoneLink.h"
#include "UObject/Object.h"

#include "RCInput.generated.h"

class APlayerController;

UENUM()
enum class ERCChannel : uint8
{
	Roll,
	Pitch,
	Yaw,
	Throttle,
	Flap,
	Spoiler,
	Count UMETA(Hidden)
};

USTRUCT()
struct FRCAxisMap
{
	GENERATED_BODY()

	/** Joystick axis index (0..5 = X, Y, Z, R, U, V), -1 = not used. */
	UPROPERTY()
	int32 Axis = -1;

	UPROPERTY()
	bool bInvert = false;

	UPROPERTY()
	float Min = -1.f;

	UPROPERTY()
	float Center = 0.f;

	UPROPERTY()
	float Max = 1.f;
};

USTRUCT()
struct FRCRate
{
	GENERATED_BODY()

	UPROPERTY()
	float Rate = 1.f;

	UPROPERTY()
	float Expo = 0.3f;
};

/** Saved in Saved/Config/Windows/Game.ini. */
UCLASS(Config = Game)
class SKYFIELDRC_API URCInputSettings : public UObject
{
	GENERATED_BODY()

public:
	URCInputSettings();

	/** Indexed by ERCChannel. */
	UPROPERTY(Config)
	TArray<FRCAxisMap> Axes;

	/** Roll, pitch, yaw. */
	UPROPERTY(Config)
	TArray<FRCRate> Rates;

	UPROPERTY(Config)
	float Deadband = 0.02f;

	static URCInputSettings* Get();
};

/** Stick positions after calibration, rates and expo. */
struct FRCSticks
{
	float Roll = 0;     ///< -1..1, + = right
	float Pitch = 0;    ///< -1..1, + = pull (nose up)
	float Yaw = 0;      ///< -1..1, + = right
	float Throttle = 0; ///< 0..1
	float Flap = 0;     ///< 0..1
	float Spoiler = 0;  ///< 0..1
};

enum class ERCInputSource : uint8
{
	Keyboard,
	Joystick,
	Phone
};

class SKYFIELDRC_API FRCInputProcessor
{
public:
	void Update(APlayerController* PC, float Dt, double Now);

	FRCSticks Sticks;
	/** Before rates/expo, for the HUD stick display. */
	FRCSticks Raw;
	ERCInputSource Source = ERCInputSource::Keyboard;
	FRCJoystickState Joy;
	/** The phone controller (owned by the player controller), null when off. */
	FRCPhoneLink* Phone = nullptr;
	/** The phone is the source but its packets stopped: surfaces centred, throttle closed. */
	bool bFailsafe = false;

	// --- calibration: move every stick to its limits, centre them, then Finish
	bool IsCalibrating() const { return bCalibrating; }
	void StartCalibration();
	void FinishCalibration();
	void CancelCalibration() { bCalibrating = false; }

	// --- channel detection: move the named stick in the prompted direction
	bool IsDetecting() const { return DetectChannel != ERCChannel::Count; }
	ERCChannel DetectingChannel() const { return DetectChannel; }
	void StartDetect(ERCChannel Channel);
	void CancelDetect() { DetectChannel = ERCChannel::Count; }
	static const TCHAR* ChannelName(ERCChannel Channel);
	static const TCHAR* DetectPrompt(ERCChannel Channel);

	/** Last message for the HUD ("Roll -> axis 1", ...). */
	FString Message;
	double MessageTime = -100;

private:
	float AxisValue(const FRCAxisMap& M, bool bBipolar) const;
	float ApplyExpo(float X, const FRCRate& R) const;
	void UpdateDetect(double Now);

	FRCJoystick Joystick;
	float LastAxes[FRCJoystickState::MaxAxes] = {0, 0, 0, 0, 0, 0};
	bool bHaveLastAxes = false;
	float KbThrottle = 0;
	float KbFlap = 0;
	uint16 PhoneSeq = 0;
	bool bHavePhone = false;
	FRCPhoneSticks LastPhone;

	bool bCalibrating = false;
	float CalMin[FRCJoystickState::MaxAxes] = {};
	float CalMax[FRCJoystickState::MaxAxes] = {};

	ERCChannel DetectChannel = ERCChannel::Count;
	float DetectBase[FRCJoystickState::MaxAxes] = {};
};
