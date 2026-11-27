#include "Input/RCInput.h"

#include "GameFramework/PlayerController.h"
#include "InputCoreTypes.h"

URCInputSettings::URCInputSettings()
{
	// typical USB transmitter (mode 2): ch1 aileron, ch2 elevator, ch3 throttle, ch4 rudder
	Axes.SetNum(static_cast<int32>(ERCChannel::Count));
	Axes[static_cast<int32>(ERCChannel::Roll)].Axis = 0;
	Axes[static_cast<int32>(ERCChannel::Pitch)].Axis = 1;
	Axes[static_cast<int32>(ERCChannel::Pitch)].bInvert = true;
	Axes[static_cast<int32>(ERCChannel::Throttle)].Axis = 2;
	Axes[static_cast<int32>(ERCChannel::Yaw)].Axis = 3;
	Rates.SetNum(3);
	Rates[2].Expo = 0.2f;
}

URCInputSettings* URCInputSettings::Get()
{
	URCInputSettings* S = GetMutableDefault<URCInputSettings>();
	// older or hand-edited config files may have fewer entries
	if (S->Axes.Num() < static_cast<int32>(ERCChannel::Count)) S->Axes.SetNum(static_cast<int32>(ERCChannel::Count));
	if (S->Rates.Num() < 3) S->Rates.SetNum(3);
	return S;
}

const TCHAR* FRCInputProcessor::ChannelName(ERCChannel Channel)
{
	switch (Channel)
	{
	case ERCChannel::Roll: return TEXT("Aileron (roll)");
	case ERCChannel::Pitch: return TEXT("Elevator (pitch)");
	case ERCChannel::Yaw: return TEXT("Rudder (yaw)");
	case ERCChannel::Throttle: return TEXT("Throttle");
	case ERCChannel::Flap: return TEXT("Flaps");
	case ERCChannel::Spoiler: return TEXT("Spoiler");
	default: return TEXT("?");
	}
}

const TCHAR* FRCInputProcessor::DetectPrompt(ERCChannel Channel)
{
	switch (Channel)
	{
	case ERCChannel::Roll: return TEXT("Move the AILERON stick fully RIGHT");
	case ERCChannel::Pitch: return TEXT("Pull the ELEVATOR stick fully BACK (towards you)");
	case ERCChannel::Yaw: return TEXT("Move the RUDDER stick fully RIGHT");
	case ERCChannel::Throttle: return TEXT("Move the THROTTLE from idle to FULL");
	case ERCChannel::Flap: return TEXT("Move the FLAP switch/slider to fully DEPLOYED");
	case ERCChannel::Spoiler: return TEXT("Move the SPOILER switch/slider to fully DEPLOYED");
	default: return TEXT("");
	}
}

float FRCInputProcessor::AxisValue(const FRCAxisMap& M, bool bBipolar) const
{
	if (M.Axis < 0 || M.Axis >= FRCJoystickState::MaxAxes) return bBipolar ? 0.f : -1.f;
	const float V = Joy.Axes[M.Axis];
	float Out;
	if (bBipolar)
	{
		Out = V >= M.Center ? (V - M.Center) / FMath::Max(1e-3f, M.Max - M.Center) : (V - M.Center) / FMath::Max(1e-3f, M.Center - M.Min);
	}
	else
	{
		Out = (V - M.Min) / FMath::Max(1e-3f, M.Max - M.Min) * 2.f - 1.f;
	}
	Out = FMath::Clamp(Out, -1.f, 1.f);
	return M.bInvert ? -Out : Out;
}

float FRCInputProcessor::ApplyExpo(float X, const FRCRate& R) const
{
	const float Db = URCInputSettings::Get()->Deadband;
	const float S = FMath::Sign(X);
	float A = FMath::Abs(X);
	A = A < Db ? 0.f : (A - Db) / (1.f - Db);
	return S * R.Rate * (R.Expo * A * A * A + (1.f - R.Expo) * A);
}

void FRCInputProcessor::Update(APlayerController* PC, float Dt, double Now)
{
	URCInputSettings* Set = URCInputSettings::Get();
	Joystick.Poll(Now, Joy);

	auto Key = [PC](const FKey& K) { return PC && PC->IsInputKeyDown(K) ? 1.f : 0.f; };
	const bool bKbActive = Key(EKeys::Up) + Key(EKeys::Down) + Key(EKeys::Left) + Key(EKeys::Right) + Key(EKeys::A) + Key(EKeys::D) +
	                           Key(EKeys::W) + Key(EKeys::S) + Key(EKeys::Q) + Key(EKeys::E) > 0.f;

	if (Joy.bConnected)
	{
		// switch to the joystick as soon as any axis moves
		bool bMoved = false;
		for (int32 i = 0; i < FRCJoystickState::MaxAxes; ++i)
		{
			if (bHaveLastAxes && FMath::Abs(Joy.Axes[i] - LastAxes[i]) > 0.02f) bMoved = true;
			LastAxes[i] = Joy.Axes[i];
		}
		bHaveLastAxes = true;
		if (bMoved) Source = ERCInputSource::Joystick;

		if (bCalibrating)
		{
			for (int32 i = 0; i < FRCJoystickState::MaxAxes; ++i)
			{
				CalMin[i] = FMath::Min(CalMin[i], Joy.Axes[i]);
				CalMax[i] = FMath::Max(CalMax[i], Joy.Axes[i]);
			}
		}
		if (IsDetecting()) UpdateDetect(Now);
	}
	else if (Source == ERCInputSource::Joystick)
	{
		Source = ERCInputSource::Keyboard;
	}
	if (bKbActive) Source = ERCInputSource::Keyboard;

	// phone: takes over when it connects or its sticks move; a silent phone is a failsafe
	FRCPhoneSticks Ph;
	const bool bPhone = Phone && Phone->IsConnected();
	if (bPhone)
	{
		Ph = Phone->GetSticks();
		if (Phone->PacketAge() < 0.5 && Ph.Seq != PhoneSeq)
		{
			const bool bMoved = !bHavePhone || Ph.bTouching || FMath::Abs(Ph.Roll - LastPhone.Roll) + FMath::Abs(Ph.Pitch - LastPhone.Pitch) +
			                                       FMath::Abs(Ph.Yaw - LastPhone.Yaw) + FMath::Abs(Ph.Throttle - LastPhone.Throttle) +
			                                       FMath::Abs(Ph.Flap - LastPhone.Flap) > 0.01f;
			if (bMoved && !bKbActive) Source = ERCInputSource::Phone;
			bHavePhone = true;
			LastPhone = Ph;
			PhoneSeq = Ph.Seq;
		}
	}
	else bHavePhone = false;
	const bool bWasFailsafe = bFailsafe;
	bFailsafe = Source == ERCInputSource::Phone && (!bPhone || Phone->PacketAge() > 0.5);
	if (bFailsafe != bWasFailsafe)
	{
		Message = bFailsafe ? TEXT("PHONE SIGNAL LOST - FAILSAFE: THROTTLE OFF") : TEXT("Phone signal back");
	}

	auto AxisOf = [Set](ERCChannel C) -> const FRCAxisMap& { return Set->Axes[static_cast<int32>(C)]; };
	if (Source == ERCInputSource::Phone)
	{
		if (bFailsafe)
		{
			Raw.Roll = Raw.Pitch = Raw.Yaw = 0.f;
			Raw.Throttle = 0.f;
		}
		else
		{
			Raw.Roll = Ph.Roll;
			Raw.Pitch = Ph.Pitch;
			Raw.Yaw = Ph.Yaw;
			Raw.Throttle = Ph.Throttle;
			Raw.Flap = Ph.Flap;
			Raw.Spoiler = Ph.Spoiler;
		}
		KbThrottle = Raw.Throttle;
		KbFlap = Raw.Flap;
	}
	else if (Source == ERCInputSource::Joystick)
	{
		Raw.Roll = AxisValue(AxisOf(ERCChannel::Roll), true);
		Raw.Pitch = AxisValue(AxisOf(ERCChannel::Pitch), true);
		Raw.Yaw = AxisValue(AxisOf(ERCChannel::Yaw), true);
		Raw.Throttle = (AxisValue(AxisOf(ERCChannel::Throttle), false) + 1.f) * 0.5f;
		Raw.Flap = AxisOf(ERCChannel::Flap).Axis >= 0 ? (AxisValue(AxisOf(ERCChannel::Flap), false) + 1.f) * 0.5f : KbFlap;
		Raw.Spoiler = AxisOf(ERCChannel::Spoiler).Axis >= 0 ? (AxisValue(AxisOf(ERCChannel::Spoiler), false) + 1.f) * 0.5f : 0.f;
		KbThrottle = Raw.Throttle;
	}
	else
	{
		// keyboard: arrows = elevator / aileron, A/D = rudder, W/S = throttle, Q/E = flaps, B = spoiler
		auto Toward = [Dt](float Cur, float Target, float Rate) {
			const float D = Target - Cur;
			return Cur + FMath::Sign(D) * FMath::Min(FMath::Abs(D), Rate * Dt);
		};
		Raw.Roll = Toward(Raw.Roll, Key(EKeys::Right) - Key(EKeys::Left), 4.f);
		Raw.Pitch = Toward(Raw.Pitch, Key(EKeys::Down) - Key(EKeys::Up), 4.f);
		Raw.Yaw = Toward(Raw.Yaw, Key(EKeys::D) - Key(EKeys::A), 4.f);
		KbThrottle = FMath::Clamp(KbThrottle + (Key(EKeys::W) - Key(EKeys::S)) * Dt * 0.6f, 0.f, 1.f);
		Raw.Throttle = KbThrottle;
		KbFlap = FMath::Clamp(KbFlap + (Key(EKeys::E) - Key(EKeys::Q)) * Dt * 0.8f, 0.f, 1.f);
		Raw.Flap = KbFlap;
		Raw.Spoiler = Key(EKeys::B);
	}
	Sticks.Roll = ApplyExpo(Raw.Roll, Set->Rates[0]);
	Sticks.Pitch = ApplyExpo(Raw.Pitch, Set->Rates[1]);
	Sticks.Yaw = ApplyExpo(Raw.Yaw, Set->Rates[2]);
	Sticks.Throttle = Raw.Throttle;
	Sticks.Flap = Raw.Flap;
	Sticks.Spoiler = Raw.Spoiler;
}

void FRCInputProcessor::StartCalibration()
{
	CancelDetect();
	bCalibrating = true;
	for (int32 i = 0; i < FRCJoystickState::MaxAxes; ++i) CalMin[i] = CalMax[i] = Joy.Axes[i];
}

void FRCInputProcessor::FinishCalibration()
{
	if (!bCalibrating) return;
	bCalibrating = false;
	URCInputSettings* Set = URCInputSettings::Get();
	for (int32 c = 0; c < static_cast<int32>(ERCChannel::Count); ++c)
	{
		FRCAxisMap& M = Set->Axes[c];
		if (M.Axis < 0 || M.Axis >= FRCJoystickState::MaxAxes) continue;
		const float Lo = CalMin[M.Axis], Hi = CalMax[M.Axis];
		if (Hi - Lo < 0.2f) continue; // this stick was not moved
		M.Min = Lo;
		M.Max = Hi;
		// sticks are centred when Finish is pressed (throttle may be anywhere)
		M.Center = (c == static_cast<int32>(ERCChannel::Throttle)) ? 0.5f * (Lo + Hi) : FMath::Clamp(Joy.Axes[M.Axis], Lo + 0.05f, Hi - 0.05f);
	}
	Set->SaveConfig();
	Message = TEXT("Calibration saved");
}

void FRCInputProcessor::StartDetect(ERCChannel Channel)
{
	bCalibrating = false;
	DetectChannel = Channel;
	for (int32 i = 0; i < FRCJoystickState::MaxAxes; ++i) DetectBase[i] = Joy.Axes[i];
}

void FRCInputProcessor::UpdateDetect(double Now)
{
	int32 Best = -1;
	float BestDelta = 0.f;
	for (int32 i = 0; i < FMath::Max(Joy.NumAxes, 1) && i < FRCJoystickState::MaxAxes; ++i)
	{
		const float D = Joy.Axes[i] - DetectBase[i];
		if (FMath::Abs(D) > FMath::Abs(BestDelta))
		{
			BestDelta = D;
			Best = i;
		}
	}
	if (Best < 0 || FMath::Abs(BestDelta) < 0.6f) return;
	URCInputSettings* Set = URCInputSettings::Get();
	FRCAxisMap& M = Set->Axes[static_cast<int32>(DetectChannel)];
	// any other channel on the same axis loses it
	for (FRCAxisMap& Other : Set->Axes)
	{
		if (&Other != &M && Other.Axis == Best) Other.Axis = -1;
	}
	M.Axis = Best;
	M.bInvert = BestDelta < 0.f;
	Set->SaveConfig();
	Message = FString::Printf(TEXT("%s -> axis %d%s"), ChannelName(DetectChannel), Best + 1, M.bInvert ? TEXT(" (reversed)") : TEXT(""));
	MessageTime = Now;
	DetectChannel = ERCChannel::Count;
}
