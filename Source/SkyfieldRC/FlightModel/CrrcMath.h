// Skyfield RC - CRRCSim flight model, engine-independent C++ port.
// Math helpers mirroring CRRCMath (Vector3 / Matrix33) semantics.
// Based on CRRCSim (C) Jens Wilhelm Wulf, Jan Reucker et al. - GPL v2.
#pragma once

#include <cmath>

namespace crrc
{
constexpr double kPi = 3.14159265358979323846;

constexpr double FT_TO_M = 0.3048;
constexpr double M_TO_FT = 1.0 / FT_TO_M;
constexpr double SLUG_TO_KG = 14.5939029;
constexpr double KG_TO_SLUG = 1.0 / SLUG_TO_KG;
constexpr double KG_M_M_TO_SLUG_FT_FT = KG_TO_SLUG * M_TO_FT * M_TO_FT;
constexpr double LBF_TO_N = 4.4482216152605;
constexpr double N_TO_LBF = 1.0 / LBF_TO_N;
constexpr double NM_TO_LBFFT = N_TO_LBF * M_TO_FT;

struct V3
{
	double r[3] = {0.0, 0.0, 0.0};

	V3() = default;
	V3(double a, double b, double c) { r[0] = a; r[1] = b; r[2] = c; }

	double& operator[](int i) { return r[i]; }
	double operator[](int i) const { return r[i]; }

	V3 operator+(const V3& o) const { return V3(r[0] + o.r[0], r[1] + o.r[1], r[2] + o.r[2]); }
	V3 operator-(const V3& o) const { return V3(r[0] - o.r[0], r[1] - o.r[1], r[2] - o.r[2]); }
	V3 operator*(double s) const { return V3(r[0] * s, r[1] * s, r[2] * s); }
	V3& operator+=(const V3& o) { r[0] += o.r[0]; r[1] += o.r[1]; r[2] += o.r[2]; return *this; }
	V3& operator*=(double s) { r[0] *= s; r[1] *= s; r[2] *= s; return *this; }

	double Length() const { return std::sqrt(r[0] * r[0] + r[1] * r[1] + r[2] * r[2]); }
	bool IsFinite() const { return std::isfinite(r[0]) && std::isfinite(r[1]) && std::isfinite(r[2]); }
};

inline double Dot(const V3& a, const V3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

/** CRRCMath Vector3 operator* (cross product). */
inline V3 Cross(const V3& a, const V3& b)
{
	return V3(a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]);
}

struct M3
{
	double v[3][3] = {{0, 0, 0}, {0, 0, 0}, {0, 0, 0}};

	static M3 Identity()
	{
		M3 m;
		m.v[0][0] = m.v[1][1] = m.v[2][2] = 1.0;
		return m;
	}

	/** M * a */
	V3 Mul(const V3& a) const
	{
		return V3(v[0][0] * a[0] + v[0][1] * a[1] + v[0][2] * a[2],
		          v[1][0] * a[0] + v[1][1] * a[1] + v[1][2] * a[2],
		          v[2][0] * a[0] + v[2][1] * a[1] + v[2][2] * a[2]);
	}

	/** M^T * a (CRRCMath multrans) */
	V3 MulT(const V3& a) const
	{
		return V3(v[0][0] * a[0] + v[1][0] * a[1] + v[2][0] * a[2],
		          v[0][1] * a[0] + v[1][1] * a[1] + v[2][1] * a[2],
		          v[0][2] * a[0] + v[1][2] * a[1] + v[2][2] * a[2]);
	}

	M3 operator*(const M3& b) const
	{
		M3 o;
		for (int i = 0; i < 3; ++i)
			for (int j = 0; j < 3; ++j)
				o.v[i][j] = v[i][0] * b.v[0][j] + v[i][1] * b.v[1][j] + v[i][2] * b.v[2][j];
		return o;
	}

	M3 Transposed() const
	{
		M3 o;
		for (int i = 0; i < 3; ++i)
			for (int j = 0; j < 3; ++j)
				o.v[i][j] = v[j][i];
		return o;
	}
};

/** Rotation of point p about an axis through origin (right-hand rule, Rodrigues). */
inline V3 RotateAbout(const V3& p, const V3& origin, const V3& axis, double angle)
{
	const double l = axis.Length() > 0.0 ? axis.Length() : 1.0;
	const V3 k = axis * (1.0 / l);
	const V3 d = p - origin;
	const double c = std::cos(angle), s = std::sin(angle);
	const V3 kd = Cross(k, d);
	const double kdot = Dot(k, d) * (1.0 - c);
	return origin + d * c + kd * s + k * kdot;
}

/** CRRCSim LocalToBody matrix from Euler angles (3-2-1). */
inline M3 EulerToLocalToBody(double phi, double theta, double psi)
{
	const double cf = std::cos(phi), sf = std::sin(phi);
	const double ct = std::cos(theta), st = std::sin(theta);
	const double cp = std::cos(psi), sp = std::sin(psi);
	M3 m;
	m.v[0][0] = ct * cp;                  m.v[0][1] = ct * sp;                  m.v[0][2] = -st;
	m.v[1][0] = sf * st * cp - cf * sp;   m.v[1][1] = sf * st * sp + cf * cp;   m.v[1][2] = sf * ct;
	m.v[2][0] = cf * st * cp + sf * sp;   m.v[2][1] = cf * st * sp - sf * cp;   m.v[2][2] = cf * ct;
	return m;
}
} // namespace crrc
