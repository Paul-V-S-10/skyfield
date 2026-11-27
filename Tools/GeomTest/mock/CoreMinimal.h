// Minimal stand-ins for the Unreal types used by RCAircraftGeometry.cpp, so the
// procedural aircraft can be built and inspected without the engine.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

using int32 = std::int32_t;
using uint32 = std::uint32_t;
using uint8 = std::uint8_t;

#define UE_DOUBLE_PI 3.14159265358979323846
#define UE_SMALL_NUMBER 1.e-8

template <typename T> T&& MoveTemp(T& v) { return static_cast<T&&>(v); }
using std::swap;
template <typename T> void Swap(T& a, T& b) { std::swap(a, b); }

struct FMath
{
	template <typename T> static T Abs(T v) { return v < 0 ? -v : v; }
	template <typename T> static T Sign(T v) { return v > 0 ? T(1) : (v < 0 ? T(-1) : T(0)); }
	template <typename T> static T Min(T a, T b) { return a < b ? a : b; }
	template <typename T> static T Max(T a, T b) { return a > b ? a : b; }
	template <typename T> static T Clamp(T v, T lo, T hi) { return v < lo ? lo : (v > hi ? hi : v); }
	static double Cos(double v) { return std::cos(v); }
	static double Sin(double v) { return std::sin(v); }
	static double Sqrt(double v) { return std::sqrt(v); }
	static double Pow(double a, double b) { return std::pow(a, b); }
};

struct FVector
{
	double X = 0, Y = 0, Z = 0;
	FVector() = default;
	explicit FVector(double v) : X(v), Y(v), Z(v) {}
	FVector(double x, double y, double z) : X(x), Y(y), Z(z) {}
	FVector operator+(const FVector& o) const { return {X + o.X, Y + o.Y, Z + o.Z}; }
	FVector operator-(const FVector& o) const { return {X - o.X, Y - o.Y, Z - o.Z}; }
	FVector operator-() const { return {-X, -Y, -Z}; }
	FVector operator*(double s) const { return {X * s, Y * s, Z * s}; }
	FVector operator*(const FVector& o) const { return {X * o.X, Y * o.Y, Z * o.Z}; }
	FVector& operator+=(const FVector& o) { X += o.X; Y += o.Y; Z += o.Z; return *this; }
	FVector& operator*=(const FVector& o) { X *= o.X; Y *= o.Y; Z *= o.Z; return *this; }
	double Size() const { return std::sqrt(X * X + Y * Y + Z * Z); }
	double SizeSquared() const { return X * X + Y * Y + Z * Z; }
	FVector GetSafeNormal(double Tol = UE_SMALL_NUMBER, const FVector& Def = FVector(0, 0, 0)) const
	{
		const double s = SizeSquared();
		if (s <= Tol) return Def;
		return *this * (1.0 / std::sqrt(s));
	}
	static double DotProduct(const FVector& a, const FVector& b) { return a.X * b.X + a.Y * b.Y + a.Z * b.Z; }
	static FVector CrossProduct(const FVector& a, const FVector& b)
	{
		return {a.Y * b.Z - a.Z * b.Y, a.Z * b.X - a.X * b.Z, a.X * b.Y - a.Y * b.X};
	}
	static const FVector ZeroVector;
};
inline const FVector FVector::ZeroVector(0, 0, 0);
inline FVector operator*(double s, const FVector& v) { return v * s; }

struct FVector2D
{
	double X = 0, Y = 0;
	FVector2D() = default;
	FVector2D(double x, double y) : X(x), Y(y) {}
};

struct FQuat
{
	double X = 0, Y = 0, Z = 0, W = 1;
	FQuat() = default;
	FQuat(const FVector& Axis, double Angle)
	{
		const double s = std::sin(Angle * 0.5);
		X = Axis.X * s; Y = Axis.Y * s; Z = Axis.Z * s; W = std::cos(Angle * 0.5);
	}
	FVector RotateVector(const FVector& V) const
	{
		const FVector Q(X, Y, Z);
		const FVector T = FVector::CrossProduct(Q, V) * 2.0;
		return V + (T * W) + FVector::CrossProduct(Q, T);
	}
	static FQuat FindBetweenNormals(const FVector& A, const FVector& B)
	{
		const FVector C = FVector::CrossProduct(A, B);
		const double D = FVector::DotProduct(A, B);
		if (C.SizeSquared() < 1e-12) return D > 0 ? FQuat() : FQuat(FVector(0, 0, 1), UE_DOUBLE_PI);
		return FQuat(C.GetSafeNormal(), std::acos(FMath::Clamp(D, -1.0, 1.0)));
	}
};

struct FColor
{
	uint8 R = 0, G = 0, B = 0, A = 255;
	FColor(uint8 r, uint8 g, uint8 b) : R(r), G(g), B(b) {}
};

struct FLinearColor
{
	float R = 0, G = 0, B = 0, A = 1;
	static FLinearColor FromSRGBColor(const FColor& C)
	{
		auto l = [](uint8 v) { const double c = v / 255.0; return float(c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4)); };
		return {l(C.R), l(C.G), l(C.B), 1.f};
	}
};

template <typename T>
class TArray
{
public:
	std::vector<T> v;
	TArray() = default;
	TArray(std::initializer_list<T> l) : v(l) {}
	TArray& operator=(std::initializer_list<T> l) { v = l; return *this; }
	int32 Num() const { return int32(v.size()); }
	int32 Add(const T& x) { v.push_back(x); return Num() - 1; }
	int32 Add(T&& x) { v.push_back(std::move(x)); return Num() - 1; }
	void Append(const TArray& o) { v.insert(v.end(), o.v.begin(), o.v.end()); }
	void Append(std::initializer_list<T> l) { v.insert(v.end(), l.begin(), l.end()); }
	void Reserve(int32 n) { v.reserve(size_t(n)); }
	void SetNum(int32 n) { v.resize(size_t(n)); }
	void SetNumZeroed(int32 n) { v.assign(size_t(n), T()); }
	void Sort() { std::sort(v.begin(), v.end()); }
	template <typename P> void Sort(P p) { std::sort(v.begin(), v.end(), p); }
	T& operator[](int32 i) { return v[size_t(i)]; }
	const T& operator[](int32 i) const { return v[size_t(i)]; }
	auto begin() { return v.begin(); }
	auto end() { return v.end(); }
	auto begin() const { return v.begin(); }
	auto end() const { return v.end(); }
};

template <typename F> using TFunction = std::function<F>;

struct FString
{
	std::string s;
};
