#include "Audio/RCSound.h"

#include <cmath>

namespace
{
constexpr float GTwoPi = 6.28318530718f;

/** One-pole smoothing coefficient for a time constant in seconds. */
float SmoothCoef(float TauS, float Sr) { return 1.f - FMath::Exp(-1.f / FMath::Max(TauS * Sr, 1.f)); }

float SoftClip(float X) { return std::tanh(X); }

/** sin(2 pi x) for x in cycles */
float SinCycles(double Phase) { return FMath::Sin(GTwoPi * static_cast<float>(Phase - FMath::FloorToDouble(Phase))); }
} // namespace

URCSynthSound::URCSynthSound(const FObjectInitializer& ObjectInitializer) : Super(ObjectInitializer)
{
	PrimaryComponentTick.bCanEverTick = false;
	bAutoActivate = true;
	SetKind(ERCSoundKind::Aircraft);
}

void URCSynthSound::SetKind(ERCSoundKind InKind)
{
	Kind = InKind;
	if (Kind == ERCSoundKind::Ambience)
	{
		NumChannels = 2;
		bAllowSpatialization = false;
		bOverrideAttenuation = false;
		return;
	}
	NumChannels = 1;
	bAllowSpatialization = true;
	bOverrideAttenuation = true;
	FSoundAttenuationSettings& A = AttenuationOverrides;
	A.bAttenuate = true;
	A.bSpatialize = true;
	// Distance fade: real sound drops 6 dB per doubling of distance (1/r). Unreal's 'natural sound'
	// model spreads its fade over the whole falloff range (only -4 dB at 45 m of 1.5 km), so use a
	// curve: volume = (4 m / r)^0.65, i.e. -3.9 dB per doubling - a little gentler than nature, so a
	// model 300 m out is still heard over the wind, like in other RC simulators.
	A.AttenuationShape = EAttenuationShape::Sphere;
	A.AttenuationShapeExtents = FVector(300.f, 0.f, 0.f); // full volume within 3 m
	A.FalloffDistance = 150000.f;                       // curve x = (distance - 3 m) / 1500 m
	A.DistanceAlgorithm = EAttenuationDistanceModel::Custom;
	FRichCurve* Curve = A.CustomAttenuationCurve.GetRichCurve();
	Curve->Reset();
	for (const float X : {0.f, 0.002f, 0.005f, 0.01f, 0.02f, 0.04f, 0.07f, 0.12f, 0.2f, 0.35f, 0.6f, 1.f})
	{
		const float R = 3.f + 1500.f * X;
		const FKeyHandle Key = Curve->AddKey(X, FMath::Min(1.f, FMath::Pow(4.f / R, 0.65f)));
		Curve->SetKeyInterpMode(Key, RCIM_Linear);
	}
	// air absorbs the high frequencies: a distant model sounds duller
	A.bAttenuateWithLPF = true;
	A.LPFRadiusMin = 4000.f;
	A.LPFRadiusMax = 90000.f;
	A.LPFFrequencyAtMin = 20000.f;
	A.LPFFrequencyAtMax = 2500.f;
}

bool URCSynthSound::Init(int32& SampleRate)
{
	Sr = static_cast<float>(SampleRate > 0 ? SampleRate : 48000);
	return true;
}

void URCSynthSound::FSvf::Set(float Fc, float Q, float SampleRate)
{
	const float G = FMath::Tan(PI * FMath::Clamp(Fc, 10.f, SampleRate * 0.45f) / SampleRate);
	K = 1.f / FMath::Max(Q, 0.05f);
	A1 = 1.f / (1.f + G * (G + K));
	A2 = G * A1;
	A3 = G * A2;
}

void URCSynthSound::FSvf::Tick(float X, float& Low, float& Band, float& High)
{
	const float V3 = X - Ic2;
	const float V1 = A1 * Ic1 + A2 * V3;
	const float V2 = Ic2 + A2 * Ic1 + A3 * V3;
	Ic1 = 2.f * V1 - Ic1;
	Ic2 = 2.f * V2 - Ic2;
	Low = V2;
	Band = V1;
	High = X - K * V1 - V2;
}

float URCSynthSound::Noise()
{
	// xorshift32 -> [-1, 1)
	Rng ^= Rng << 13;
	Rng ^= Rng >> 17;
	Rng ^= Rng << 5;
	return static_cast<float>(Rng) * (2.f / 4294967296.f) - 1.f;
}

int32 URCSynthSound::OnGenerateAudio(float* OutAudio, int32 NumSamples)
{
	if (Kind == ERCSoundKind::Ambience) GenerateAmbience(OutAudio, NumSamples / 2);
	else GenerateAircraft(OutAudio, NumSamples);
	return NumSamples;
}

void URCSynthSound::GenerateAircraft(float* Out, int32 NumFrames)
{
	const float Rps = FMath::Max(0.f, Params.PropRps.load(std::memory_order_relaxed));
	const float Blades = FMath::Clamp(Params.Blades.load(std::memory_order_relaxed), 1.f, 6.f);
	const float Tip = Params.TipSpeed.load(std::memory_order_relaxed);
	const float Load = FMath::Clamp(Params.MotorLoad.load(std::memory_order_relaxed), 0.f, 1.5f);
	const float Air = FMath::Max(0.f, Params.Airspeed.load(std::memory_order_relaxed));
	const float Roll = FMath::Max(0.f, Params.GroundRoll.load(std::memory_order_relaxed));
	const float Doppler = FMath::Clamp(Params.Doppler.load(std::memory_order_relaxed), 0.5f, 2.f);
	const float Gain = Params.Gain.load(std::memory_order_relaxed);
	const int32 Crash = Params.CrashCount.load(std::memory_order_relaxed);
	if (Crash != SeenCrash)
	{
		SeenCrash = Crash;
		CrashT = 0.f;
		CrashLevelS = Params.CrashLevel.load(std::memory_order_relaxed);
	}

	// targets (levels are relative; the mix is set so a model at full throttle 5 m away peaks near 0.6)
	const float PropTarget = Rps > 1.f ? FMath::Min(FMath::Pow(Tip / 110.f, 2.2f), 1.6f) : 0.f;
	const float MotorTarget = Rps > 1.f ? 0.10f * FMath::Sqrt(Load) * FMath::Min(1.f, Rps / 20.f) : 0.f;
	const float AirTarget = FMath::Min(FMath::Pow(Air / 28.f, 2.5f), 2.5f);
	const float RollTarget = FMath::Min(Roll / 6.f, 1.f);

	const float CFreq = SmoothCoef(0.04f, Sr);
	const float CLevel = SmoothCoef(0.06f, Sr);
	const float CDop = SmoothCoef(0.05f, Sr);

	// filters are re-tuned once per buffer (a few ms) from the smoothed values
	const float Fb = PropRpsS * Blades * DopplerS; // blade-passing frequency
	PropNoiseF.Set(FMath::Clamp(Fb * 3.5f, 400.f, 7000.f), 0.8f, Sr);
	AirF.Set((180.f + 32.f * AirspeedS) * DopplerS, 0.7f, Sr);
	HissF.Set((2200.f + 30.f * AirspeedS) * DopplerS, 1.0f, Sr);
	RollF.Set(160.f, 0.7f, Sr);
	CrashF.Set(900.f, 0.6f, Sr);
	const int32 NumHarm = Fb > 1.f ? FMath::Clamp(static_cast<int32>(0.45f * Sr / Fb), 1, 10) : 0;

	for (int32 i = 0; i < NumFrames; ++i)
	{
		PropRpsS += (Rps - PropRpsS) * CFreq;
		DopplerS += (Doppler - DopplerS) * CDop;
		PropLevelS += (PropTarget - PropLevelS) * CLevel;
		MotorLevelS += (MotorTarget - MotorLevelS) * CLevel;
		AirLevelS += (AirTarget - AirLevelS) * CLevel;
		RollLevelS += (RollTarget - RollLevelS) * CLevel;
		AirspeedS += (Air - AirspeedS) * CLevel;

		const float Rev = PropRpsS * DopplerS / Sr; // revolutions per sample at the listener
		ShaftPhase += Rev;
		PropPhase += Rev * Blades;
		MotorPhase += Rev * 7.f; // 14-pole outrunner: 7 electrical cycles per revolution
		ShaftPhase -= FMath::FloorToDouble(ShaftPhase);
		PropPhase -= FMath::FloorToDouble(PropPhase);
		MotorPhase -= FMath::FloorToDouble(MotorPhase);

		float S = 0.f;
		const float N = Noise();

		// --- propeller
		if (PropLevelS > 1e-4f)
		{
			// harmonics of the blade-passing tone by recurrence: sin(k x) = 2 cos x sin((k-1) x) - sin((k-2) x)
			// harmonic k has amplitude 1 / k^0.9
			static const float HarmW[11] = {0.f, 1.f, 0.536f, 0.372f, 0.287f, 0.235f, 0.199f, 0.174f, 0.154f, 0.138f, 0.126f};
			const float X = GTwoPi * static_cast<float>(PropPhase);
			const float C2 = 2.f * FMath::Cos(X);
			float SPrev = 0.f, SCur = FMath::Sin(X), Harm = 0.f;
			for (int32 K = 1; K <= NumHarm; ++K)
			{
				Harm += SCur * HarmW[K];
				const float SNext = C2 * SCur - SPrev;
				SPrev = SCur;
				SCur = SNext;
			}
			float Lo, Bp, Hi;
			PropNoiseF.Tick(N, Lo, Bp, Hi);
			const float Chop = 0.55f + 0.45f * FMath::Sin(X); // blade noise comes in pulses
			const float Imbalance = 0.04f * SinCycles(ShaftPhase); // a balanced prop: faint
			S += PropLevelS * (0.30f * Harm + 1.1f * Bp * Chop + Imbalance);
		}

		// --- motor whine
		if (MotorLevelS > 1e-5f)
		{
			S += MotorLevelS * (SinCycles(MotorPhase) + 0.35f * SinCycles(MotorPhase * 2.0) + 0.15f * SinCycles(MotorPhase * 6.0));
		}

		// --- air rush and hiss
		{
			float Lo, Bp, Hi;
			AirF.Tick(N, Lo, Bp, Hi);
			float HLo, HBp, HHi;
			HissF.Tick(N, HLo, HBp, HHi);
			// a band around 3 kHz, not a high-pass: white hiss up to 20 kHz sounds like static, not air
			S += AirLevelS * 0.45f * (Bp + 0.5f * HBp * FMath::Min(1.f, AirspeedS / 30.f));
		}

		// --- wheels on grass: low rumble with random bumps
		if (RollLevelS > 1e-4f)
		{
			float Lo, Bp, Hi;
			RollF.Tick(N, Lo, Bp, Hi);
			RollMod += (Noise() - RollMod) * 0.0008f;
			S += RollLevelS * 2.5f * Lo * (0.7f + 3.f * FMath::Abs(RollMod));
		}

		// --- crash: thump + crunch + crackle
		if (CrashT < 1.5f)
		{
			const float T = CrashT;
			float Lo, Bp, Hi;
			CrashF.Tick(N, Lo, Bp, Hi);
			const float Thump = FMath::Sin(GTwoPi * 50.f * T * (1.f - 0.4f * T)) * FMath::Exp(-T / 0.1f);
			const float Crunch = Bp * FMath::Exp(-T / 0.22f) * 2.2f;
			const float CrackleP = 0.004f * FMath::Exp(-T / 0.35f);
			const float Crackle = (Noise() * 0.5f + 0.5f) < CrackleP ? Noise() * 0.8f * FMath::Exp(-T / 0.4f) : 0.f;
			// harder impacts: louder, with more crunch and crackle (parts breaking)
			S += CrashLevelS * (0.9f * Thump + Crunch * CrashLevelS + Crackle * CrashLevelS * CrashLevelS);
			CrashT += 1.f / Sr;
		}

		Out[i] = Gain * SoftClip(1.5f * S);
	}
}

void URCSynthSound::GenerateAmbience(float* Out, int32 NumFrames)
{
	const float Wind = FMath::Max(0.f, Params.Wind.load(std::memory_order_relaxed));
	const float Gusty = FMath::Clamp(Params.Gustiness.load(std::memory_order_relaxed), 0.f, 2.f);
	const float Gain = Params.Gain.load(std::memory_order_relaxed);

	// gusts: a new target every 0.6-3 s, approached smoothly
	GustTimer -= NumFrames / Sr;
	if (GustTimer <= 0.f)
	{
		GustTarget = FMath::Max(0.15f, 1.f + (0.25f + Gusty) * (Noise() * 0.75f + 0.15f));
		GustTimer = 0.6f + 2.4f * (Noise() * 0.5f + 0.5f);
	}
	const float CGust = SmoothCoef(0.8f, Sr);
	const float CWind = SmoothCoef(0.5f, Sr);
	for (int32 C = 0; C < 2; ++C)
	{
		WindF[C].Set(300.f + 40.f * WindS * Gust, 0.6f, Sr);
		RustleF[C].Set(3500.f, 0.5f, Sr);
	}
	for (int32 i = 0; i < NumFrames; ++i)
	{
		Gust += (GustTarget - Gust) * CGust;
		WindS += (Wind - WindS) * CWind;
		// about -50 dBFS at 3 m/s, -38 at 7 m/s: under a model 100 m away (~-30), never masking it
		const float Level = FMath::Pow(FMath::Min(WindS / 7.f, 2.f), 1.2f) * 0.05f * Gust;
		for (int32 C = 0; C < 2; ++C)
		{
			float Lo, Bp, Hi;
			WindF[C].Tick(Noise(), Lo, Bp, Hi);
			float RLo, RBp, RHi;
			RustleF[C].Tick(Noise(), RLo, RBp, RHi);
			const float S = Level * (3.f * Lo + 0.6f * RBp * FMath::Max(0.f, Gust - 0.8f));
			Out[i * 2 + C] = Gain * SoftClip(S);
		}
	}
}
