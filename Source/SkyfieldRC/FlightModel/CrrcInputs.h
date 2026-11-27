// Skyfield RC - control inputs with CRRCSim TSimInputs ranges and sign conventions.
#pragma once

#include <string>

namespace crrc
{
struct SimInputs
{
	double aileron = 0;  ///< -0.5 .. 0.5, + = roll right
	double elevator = 0; ///< -0.5 .. 0.5, + = push (nose down)
	double rudder = 0;   ///< -0.5 .. 0.5, + = yaw left (CRRCSim convention)
	double throttle = 0; ///< 0 .. 1
	double flap = 0;     ///< 0 .. 1
	double spoiler = 0;  ///< 0 .. 1
	double retract = 0;  ///< 0 = gear down, 1 = retracted
	double pitch = 1;    ///< propeller pitch multiplier
};

enum class Steering
{
	Nothing,
	Aileron,
	Elevator,
	Rudder,
	Throttle,
	Flap,
	Spoiler,
	Retract,
	Pitch
};

inline Steering SteeringFromString(const std::string& S)
{
	if (S == "AILERON") return Steering::Aileron;
	if (S == "ELEVATOR") return Steering::Elevator;
	if (S == "RUDDER") return Steering::Rudder;
	if (S == "THROTTLE") return Steering::Throttle;
	if (S == "FLAP") return Steering::Flap;
	if (S == "SPOILER") return Steering::Spoiler;
	if (S == "RETRACT") return Steering::Retract;
	if (S == "PITCH") return Steering::Pitch;
	return Steering::Nothing;
}

inline double InputValue(const SimInputs& In, Steering S)
{
	switch (S)
	{
	case Steering::Aileron: return In.aileron;
	case Steering::Elevator: return In.elevator;
	case Steering::Rudder: return In.rudder;
	case Steering::Throttle: return In.throttle;
	case Steering::Flap: return In.flap;
	case Steering::Spoiler: return In.spoiler;
	case Steering::Retract: return In.retract;
	case Steering::Pitch: return In.pitch;
	default: return 0.0;
	}
}

/** CRRCSim doubles the control input for animations of these channels. */
inline bool IsDoubledChannel(Steering S)
{
	return S == Steering::Elevator || S == Steering::Aileron || S == Steering::Rudder || S == Steering::Flap || S == Steering::Pitch;
}
} // namespace crrc
