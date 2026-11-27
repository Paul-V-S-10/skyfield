// Skyfield RC - Dryden turbulence (MIL-HDBK-1797 digital filter form).
// Port of calculate_gust() in CRRCSim src/mod_windfield/windfield.cpp - GPL v2.
#pragma once

#include <random>

#include "CrrcMath.h"

namespace crrc
{
class DrydenGust
{
public:
	/** relative turbulence intensity (CRRCSim "turbulence" setting) */
	double intensity = 1.0;

	void Reset()
	{
		vGust = vGustOld = wGust = V3();
	}

	/**
	 * @param Dt        time step (s)
	 * @param Altitude  height above ground (ft)
	 * @param Vrel      airspeed (ft/s)
	 * @param B         wingspan (ft)
	 * @param VAir      airmass velocity, local NED (ft/s)
	 * @param L2B       local-to-body matrix
	 * @param OutV,OutW linear (ft/s) and rotational (rad/s) gusts, body axes
	 */
	void Calc(double Dt, double Altitude, double Vrel, double B, const V3& VAir, const M3& L2B, V3& OutV, V3& OutW)
	{
		const double VWind = VAir.Length();
		OutV = OutW = V3();
		if (intensity * VWind == 0.0 || B <= 0.0) return;
		const double N0 = VAir[0] / VWind, N1 = VAir[1] / VWind;
		M3 W2L;
		W2L.v[0][0] = N0; W2L.v[0][1] = -N1;
		W2L.v[1][0] = N1; W2L.v[1][1] = N0;
		W2L.v[2][2] = 1;
		vGustOld = vGust;
		const double VDt = Dt * Vrel;
		const double Alt = Altitude < 1000 ? (Altitude > 10 ? Altitude : 10) : 1000;
		const double Factor = 1.0 / (0.177 + 0.000823 * Alt);
		const double Pid4b = kPi / (4 * B), Pid3b = kPi / (3 * B);
		V3 L(Alt * std::pow(Factor, 1.2), 0, 0.5 * Alt);
		L[1] = 0.5 * L[0];
		const double SigW0 = 0.1 * VWind;
		const double SigU0 = SigW0 * std::pow(Factor, 0.4);
		V3 Sig(SigU0, SigU0, SigW0);
		auto Rotate = [&](const V3& D) {
			M3 T;
			T.v[0][0] = D[0]; T.v[1][1] = D[1]; T.v[2][2] = D[2];
			T = W2L * (T * W2L.Transposed());
			T = L2B * (T * L2B.Transposed());
			return V3(T.v[0][0], T.v[1][1], T.v[2][2]);
		};
		L = Rotate(L);
		Sig = Rotate(Sig);
		const double Temp = std::sqrt(2 * L[2] * B);
		const double Lp = Temp / 2.6;
		const double SigP = 1.9 * Sig[2] / Temp;
		const double Au = VDt / L[0], Av = VDt / L[1], Aw = VDt / L[2], Ap = VDt / Lp;
		const double Aq = Pid4b * VDt, Ar = Pid3b * VDt;
		vGust[0] = (1 - Au) * vGust[0] + std::sqrt(2 * Au) * Sig[0] * Normal();
		vGust[1] = (1 - Av) * vGust[1] + std::sqrt(2 * Av) * Sig[1] * Normal();
		vGust[2] = (1 - Aw) * vGust[2] + std::sqrt(2 * Aw) * Sig[2] * Normal();
		wGust[0] = (1 - Ap) * wGust[0] + std::sqrt(2 * Ap) * SigP * Normal();
		wGust[1] = (1 - Aq) * wGust[1] - Pid4b * (vGust[2] - vGustOld[2]);
		wGust[2] = (1 - Ar) * wGust[2] + Pid3b * (vGust[1] - vGustOld[1]);
		if (!vGust.IsFinite()) vGust = V3();
		if (!wGust.IsFinite()) wGust = V3();
		OutV = vGust * intensity;
		OutW = wGust * intensity;
	}

private:
	V3 vGust, vGustOld, wGust;
	std::mt19937 Rng{12345u};
	std::normal_distribution<double> Dist{0.0, 1.0};
	double Normal() { return Dist(Rng); }
};
} // namespace crrc
