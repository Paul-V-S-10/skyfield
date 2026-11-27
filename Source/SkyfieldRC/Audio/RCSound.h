// Skyfield RC - procedural sound. No recorded samples: the sound is synthesised on the audio
// thread from the flight model's state, so it follows the motor exactly.
//
//  Aircraft (3D, attached to the plane):
//   - propeller: blade-passing tone (blades x revolutions/s) with harmonics, a once-per-rev
//     imbalance and broadband blade noise chopped at the blade rate; loudness from tip speed
//   - motor: the whine of a 14-pole brushless outrunner (7 x revolutions/s), louder under load
//   - air rush: band-passed noise rising in pitch and level with airspeed (the hiss of a glider pass)
//   - wheels rumbling on the grass, and a crash (thump + crunch)
//   Doppler (pitch rises on approach, drops after a pass) is computed on the game thread from the
//   plane's and the listener's velocities; distance fades and muffles it (attenuation with air LPF).
//
//  Ambience (2D stereo, at the listener): wind in the ears, with gusts, scaled by the sim wind.
#pragma once

#include "CoreMinimal.h"
#include "Components/SynthComponent.h"

#include <atomic>

#include "RCSound.generated.h"

UENUM()
enum class ERCSoundKind : uint8
{
	Aircraft,
	Ambience
};

/** Set by the game thread every frame, read by the audio thread. */
struct FRCSoundParams
{
	std::atomic<float> PropRps{0.f};      ///< propeller revolutions per second (0 = stopped / no motor)
	std::atomic<float> Blades{2.f};
	std::atomic<float> TipSpeed{0.f};     ///< propeller tip speed, m/s
	std::atomic<float> MotorLoad{0.f};    ///< 0..1, motor current relative to about full throttle
	std::atomic<float> Airspeed{0.f};     ///< m/s
	std::atomic<float> GroundRoll{0.f};   ///< m/s while the wheels touch the ground
	std::atomic<float> Doppler{1.f};      ///< frequency factor at the listener
	std::atomic<float> Wind{0.f};         ///< ambience: wind speed, m/s
	std::atomic<float> Gustiness{0.f};    ///< ambience: 0 calm .. 1.2 very gusty
	std::atomic<int32> CrashCount{0};     ///< incremented once per crash
	std::atomic<float> CrashLevel{1.f};   ///< loudness of that crash, ~0.25 (bump) .. 1.6 (high-speed impact)
	std::atomic<float> Gain{1.f};
};

UCLASS(ClassGroup = SkyfieldRC)
class SKYFIELDRC_API URCSynthSound : public USynthComponent
{
	GENERATED_BODY()

public:
	URCSynthSound(const FObjectInitializer& ObjectInitializer);

	/** Call before the component is registered: sets channels and spatialisation. */
	void SetKind(ERCSoundKind InKind);

	FRCSoundParams Params;

protected:
	virtual bool Init(int32& SampleRate) override;
	virtual int32 OnGenerateAudio(float* OutAudio, int32 NumSamples) override;

private:
	/** Topology-preserving state variable filter (Simper). */
	struct FSvf
	{
		float Ic1 = 0.f, Ic2 = 0.f;
		float A1 = 0.f, A2 = 0.f, A3 = 0.f, K = 1.f;
		void Set(float Fc, float Q, float Sr);
		/** Returns low, band and high pass. */
		void Tick(float X, float& Low, float& Band, float& High);
	};

	float Noise();
	void GenerateAircraft(float* Out, int32 NumFrames);
	void GenerateAmbience(float* Out, int32 NumFrames);

	ERCSoundKind Kind = ERCSoundKind::Aircraft;
	float Sr = 48000.f;
	uint32 Rng = 0x9E3779B9u;

	// aircraft state (audio thread)
	double PropPhase = 0.0;   ///< blade-passing phase, cycles
	double ShaftPhase = 0.0;  ///< once per revolution, cycles
	double MotorPhase = 0.0;  ///< electrical phase, cycles
	float PropRpsS = 0.f, DopplerS = 1.f;
	float PropLevelS = 0.f, MotorLevelS = 0.f, AirLevelS = 0.f, RollLevelS = 0.f;
	float AirspeedS = 0.f;
	FSvf PropNoiseF, AirF, HissF, RollF, CrashF;
	float RollMod = 0.f;
	int32 SeenCrash = 0;
	float CrashLevelS = 1.f;
	float CrashT = 10.f;

	// ambience state
	FSvf WindF[2], RustleF[2];
	float Gust = 1.f, GustTarget = 1.f, GustTimer = 0.f, WindS = 0.f;
};
