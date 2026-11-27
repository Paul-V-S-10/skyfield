#include "Aircraft/RCAircraftGeometry.h"

namespace
{
/** Set to true if aircraft ever render inside-out (Unreal front-face winding). */
constexpr bool GRCFlipWinding = false;

using FRCAirfoil = TArray<FVector2D>; // (x, up) in chord units

FLinearColor RCHexColor(uint32 Hex)
{
	return FLinearColor::FromSRGBColor(FColor(static_cast<uint8>((Hex >> 16) & 255), static_cast<uint8>((Hex >> 8) & 255), static_cast<uint8>(Hex & 255)));
}

double RCSmooth01(double X)
{
	const double T = FMath::Clamp(X, 0.0, 1.0);
	return T * T * (3.0 - 2.0 * T);
}

/** NACA 4-digit section, closed: trailing edge -> over the top -> leading edge -> bottom -> trailing edge. */
FRCAirfoil RCAirfoil(int32 N, double T, double M, double P)
{
	auto Yt = [T](double X) {
		return 5.0 * T * (0.2969 * FMath::Sqrt(X) - 0.126 * X - 0.3516 * X * X + 0.2843 * X * X * X - 0.1036 * X * X * X * X);
	};
	auto Yc = [M, P](double X) {
		if (M == 0.0) return 0.0;
		return X < P ? M / (P * P) * (2.0 * P * X - X * X) : M / ((1.0 - P) * (1.0 - P)) * (1.0 - 2.0 * P + 2.0 * P * X - X * X);
	};
	TArray<double> Xs;
	for (int32 i = 0; i <= N; ++i) Xs.Add(0.5 * (1.0 - FMath::Cos(UE_DOUBLE_PI * i / N))); // cosine spacing
	FRCAirfoil Out;
	for (int32 i = N; i >= 0; --i) Out.Add(FVector2D(Xs[i], Yc(Xs[i]) + Yt(Xs[i]))); // top, TE -> LE
	for (int32 i = 1; i <= N; ++i) Out.Add(FVector2D(Xs[i], Yc(Xs[i]) - Yt(Xs[i]))); // bottom, LE -> TE
	return Out;
}

struct FRCPanelDef
{
	double Y0 = 0, Y1 = 1;
	TFunction<double(double)> Chord;
	TFunction<double(double)> Le; ///< leading edge x (body)
	TFunction<double(double)> Z;  ///< reference z (body, down +)
	const FRCAirfoil* Section = nullptr;
	double F0 = 0, F1 = 1; ///< chord fraction range to build
	int32 Stations = 8;
	TFunction<double(double)> UvSpan;
};

double RCInterpSection(const TArray<FVector2D>& Arr, double X)
{
	for (int32 i = 0; i + 1 < Arr.Num(); ++i)
	{
		const FVector2D& A = Arr[i];
		const FVector2D& B = Arr[i + 1];
		if ((X - A.X) * (X - B.X) <= 0.0 && A.X != B.X) return A.Y + (B.Y - A.Y) * (X - A.X) / (B.X - A.X);
	}
	return 0.0;
}

/** Sweeps the airfoil between chord fractions [F0, F1] along y. Closed, capped shell. */
FRCMesh RCPanel(const FRCPanelDef& D)
{
	const FRCAirfoil& Sec = *D.Section;
	const int32 NTop = (Sec.Num() + 1) / 2;
	TArray<FVector2D> Top, Bot;
	for (int32 i = 0; i < NTop; ++i) Top.Add(Sec[i]);
	for (int32 i = NTop - 1; i < Sec.Num(); ++i) Bot.Add(Sec[i]);

	auto Inner = [&D](const TArray<FVector2D>& Arr) {
		TArray<double> R;
		for (const FVector2D& P : Arr)
			if (P.X > D.F0 + 1e-4 && P.X < D.F1 - 1e-4) R.Add(P.X);
		return R;
	};
	TArray<double> TopXs = Inner(Top);
	TopXs.Add(D.F1);
	TopXs.Add(D.F0);
	TopXs.Sort([](double A, double B) { return A > B; });
	TArray<double> BotXs = Inner(Bot);
	BotXs.Add(D.F0);
	BotXs.Add(D.F1);
	BotXs.Sort();

	struct FClip
	{
		double X, Z, V;
	};
	TArray<FClip> Clip;
	for (double X : TopXs) Clip.Add({X, RCInterpSection(Top, X), 0.5 * (1.0 - X)});
	for (int32 i = 1; i < BotXs.Num(); ++i) Clip.Add({BotXs[i], RCInterpSection(Bot, BotXs[i]), 0.5 + 0.5 * BotXs[i]});
	const int32 Ring = Clip.Num();

	FRCMesh M;
	for (int32 s = 0; s <= D.Stations; ++s)
	{
		const double Y = D.Y0 + (D.Y1 - D.Y0) * s / D.Stations;
		const double C = D.Chord(Y), LeX = D.Le(Y), Z0 = D.Z(Y);
		for (const FClip& Cl : Clip)
		{
			M.P.Add(FVector(LeX - Cl.X * C, Y, Z0 - Cl.Z * C)); // airfoil "up" is -z in body axes
			M.UV.Add(FVector2D(D.UvSpan ? D.UvSpan(Y) : 0.0, Cl.V));
		}
	}
	for (int32 s = 0; s < D.Stations; ++s)
	{
		for (int32 i = 0; i < Ring; ++i)
		{
			const int32 A = s * Ring + i, B = s * Ring + (i + 1) % Ring;
			const int32 A2 = A + Ring, B2 = B + Ring;
			M.I.Append({A, A2, B, B, A2, B2});
		}
	}
	for (int32 s : {0, D.Stations})
	{
		const int32 Base = s * Ring;
		// the ring runs with its normal towards -y, so the y0 cap keeps that
		// order and the y1 cap reverses it (both then face outward like the sides)
		for (int32 i = 1; i < Ring - 1; ++i)
		{
			if (s == 0) M.I.Append({Base, Base + i, Base + i + 1});
			else M.I.Append({Base, Base + i + 1, Base + i});
		}
	}
	M.OrientOutward();
	return M;
}

/** Lofted fuselage: superelliptic sections along x. Profile(t) = (half-width, half-height, z-centre) factors. */
FRCMesh RCFuselage(double Len, double XNose, double RMax, const TFunction<FVector(double)>& Profile)
{
	constexpr int32 NX = 48, NR = 28;
	constexpr double K = 2.0 / 2.6; // superellipse exponent 2.6
	FRCMesh M;
	for (int32 i = 0; i <= NX; ++i)
	{
		const double T = static_cast<double>(i) / NX;
		const double X = XNose - T * Len;
		const FVector Pr = Profile(T);
		for (int32 j = 0; j <= NR; ++j)
		{
			const double A = static_cast<double>(j) / NR * 2.0 * UE_DOUBLE_PI; // 0 = bottom (z+)
			const double Ca = FMath::Cos(A), Sa = FMath::Sin(A);
			const double Y = FMath::Sign(Sa) * FMath::Pow(FMath::Abs(Sa), K) * Pr.X * RMax;
			const double Z = Pr.Z * RMax + FMath::Sign(Ca) * FMath::Pow(FMath::Abs(Ca), K) * Pr.Y * RMax;
			M.P.Add(FVector(X, Y, Z));
			M.UV.Add(FVector2D(T, static_cast<double>(j) / NR));
		}
	}
	for (int32 i = 0; i < NX; ++i)
	{
		for (int32 j = 0; j < NR; ++j)
		{
			const int32 A = i * (NR + 1) + j, B = A + 1, C = A + NR + 1, D = C + 1;
			M.I.Append({A, C, B, B, C, D});
		}
	}
	M.OrientOutward();
	return M;
}

FRCMesh RCEllipsoid(const FVector& Radii, const FVector& Center)
{
	constexpr int32 Seg = 32, Rings = 16;
	FRCMesh M;
	for (int32 r = 0; r <= Rings; ++r)
	{
		const double Th = UE_DOUBLE_PI * r / Rings;
		for (int32 s = 0; s <= Seg; ++s)
		{
			const double Ph = 2.0 * UE_DOUBLE_PI * s / Seg;
			const FVector U(FMath::Cos(Th), FMath::Sin(Th) * FMath::Cos(Ph), FMath::Sin(Th) * FMath::Sin(Ph));
			M.P.Add(Center + U * Radii);
			M.UV.Add(FVector2D(static_cast<double>(s) / Seg, static_cast<double>(r) / Rings));
		}
	}
	for (int32 r = 0; r < Rings; ++r)
	{
		for (int32 s = 0; s < Seg; ++s)
		{
			const int32 A = r * (Seg + 1) + s, B = A + 1, C = A + Seg + 1, D = C + 1;
			M.I.Append({A, C, B, B, C, D});
		}
	}
	M.OrientOutward();
	return M;
}

/** Closed cylinder of radius 1 along x from 0 to 1. */
FRCMesh RCUnitCylinderX(int32 Seg)
{
	FRCMesh M;
	for (int32 e = 0; e < 2; ++e)
	{
		for (int32 s = 0; s <= Seg; ++s)
		{
			const double A = 2.0 * UE_DOUBLE_PI * s / Seg;
			M.P.Add(FVector(e, FMath::Cos(A), FMath::Sin(A)));
			M.UV.Add(FVector2D(static_cast<double>(s) / Seg, e));
		}
	}
	for (int32 s = 0; s < Seg; ++s)
	{
		const int32 A = s, B = s + 1, C = s + Seg + 1, D = C + 1;
		M.I.Append({A, B, C, B, D, C});
	}
	// caps
	for (int32 e = 0; e < 2; ++e)
	{
		const int32 Center = M.P.Num();
		M.P.Add(FVector(e, 0, 0));
		M.UV.Add(FVector2D(0.5, 0.5));
		const int32 Base = e * (Seg + 1);
		for (int32 s = 0; s < Seg; ++s)
		{
			if (e == 0) M.I.Append({Center, Base + s + 1, Base + s});
			else M.I.Append({Center, Base + s, Base + s + 1});
		}
	}
	M.OrientOutward();
	return M;
}

/** Cylindrical rod from A to B (body metres). */
FRCMesh RCRod(const FVector& A, const FVector& B, double R)
{
	FRCMesh M = RCUnitCylinderX(10);
	const FVector D = B - A;
	M.Scale(FVector(D.Size(), R, R));
	M.Rotate(FQuat::FindBetweenNormals(FVector(1, 0, 0), D.GetSafeNormal()));
	M.Translate(A);
	return M;
}

FRCMesh RCBox(const FVector& Half)
{
	FRCMesh M;
	for (int32 i = 0; i < 8; ++i)
	{
		M.P.Add(FVector((i & 1) ? Half.X : -Half.X, (i & 2) ? Half.Y : -Half.Y, (i & 4) ? Half.Z : -Half.Z));
		M.UV.Add(FVector2D((i & 1) ? 1 : 0, (i & 2) ? 1 : 0));
	}
	M.I = {0, 2, 1, 1, 2, 3, 4, 5, 6, 5, 7, 6, 0, 1, 4, 1, 5, 4, 2, 6, 3, 3, 6, 7, 0, 4, 2, 2, 4, 6, 1, 3, 5, 3, 7, 5};
	M.OrientOutward();
	return M;
}

/** Cone along x: base circle at X0, apex at X0 + Dir * H. */
FRCMesh RCCone(double R, double H, double X0, double Dir)
{
	constexpr int32 Seg = 24;
	FRCMesh M;
	for (int32 s = 0; s <= Seg; ++s)
	{
		const double A = 2.0 * UE_DOUBLE_PI * s / Seg;
		M.P.Add(FVector(X0, R * FMath::Cos(A), R * FMath::Sin(A)));
		M.UV.Add(FVector2D(static_cast<double>(s) / Seg, 0));
	}
	const int32 Apex = M.P.Num();
	M.P.Add(FVector(X0 + Dir * H, 0, 0));
	M.UV.Add(FVector2D(0.5, 1));
	const int32 Center = M.P.Num();
	M.P.Add(FVector(X0, 0, 0));
	M.UV.Add(FVector2D(0.5, 0));
	for (int32 s = 0; s < Seg; ++s)
	{
		M.I.Append({s, s + 1, Apex});
		M.I.Append({Center, s + 1, s});
	}
	M.OrientOutward();
	return M;
}

/** Surface of revolution about the x axis: Profile = (x, radius) from one end to the other. */
FRCMesh RCLathe(const TArray<FVector2D>& Profile, int32 Seg)
{
	FRCMesh M;
	for (int32 i = 0; i < Profile.Num(); ++i)
	{
		for (int32 s = 0; s <= Seg; ++s)
		{
			const double A = 2.0 * UE_DOUBLE_PI * s / Seg;
			M.P.Add(FVector(Profile[i].X, Profile[i].Y * FMath::Cos(A), Profile[i].Y * FMath::Sin(A)));
			M.UV.Add(FVector2D(static_cast<double>(s) / Seg, static_cast<double>(i) / (Profile.Num() - 1)));
		}
	}
	for (int32 i = 0; i + 1 < Profile.Num(); ++i)
	{
		for (int32 s = 0; s < Seg; ++s)
		{
			const int32 A = i * (Seg + 1) + s, B = A + 1, C = A + Seg + 1, D = C + 1;
			M.I.Append({A, C, B, B, C, D});
		}
	}
	M.OrientOutward();
	return M;
}

/** Chord factor that rounds a planform off over its last ~15 %: 1 inboard, about 0.25 at the tip. */
double RCTipRound(double Frac)
{
	return FMath::Max(0.22, FMath::Sqrt(FMath::Max(0.0, 1.0 - FMath::Pow(FMath::Clamp(Frac, 0.0, 1.0), 8.0))));
}

/** A propeller blade along +y from R0 to R1: tapered, twisted (pitch P), thin cambered airfoil. */
FRCMesh RCBlade(double R0, double R1, double D, double P)
{
	const FRCAirfoil Sec = RCAirfoil(10, 0.1, 0.04, 0.3);
	constexpr int32 N = 12;
	FRCMesh M;
	const int32 Ring = Sec.Num();
	for (int32 i = 0; i <= N; ++i)
	{
		const double T = static_cast<double>(i) / N;
		const double R = R0 + (R1 - R0) * T;
		// chord: widest at ~30 % radius, rounded tip
		const double C = D * (0.055 + 0.07 * FMath::Sin(UE_DOUBLE_PI * FMath::Min(1.0, 0.35 + 0.75 * T))) * RCTipRound(T);
		const double Beta = FMath::Atan2(P, 2.0 * UE_DOUBLE_PI * FMath::Max(R, 0.25 * D * 0.5)); // blade angle
		const FVector ChordDir(-FMath::Sin(Beta), 0, FMath::Cos(Beta)); // leading edge towards -this
		const FVector Up(FMath::Cos(Beta), 0, FMath::Sin(Beta));        // thickness: towards the front
		for (const FVector2D& Pt : Sec)
		{
			M.P.Add(FVector(0, R, 0) + ChordDir * (Pt.X - 0.35) * C + Up * Pt.Y * C);
			M.UV.Add(FVector2D(T, Pt.X));
		}
	}
	for (int32 i = 0; i < N; ++i)
	{
		for (int32 k = 0; k < Ring; ++k)
		{
			const int32 A = i * Ring + k, B = i * Ring + (k + 1) % Ring;
			M.I.Append({A, A + Ring, B, B, A + Ring, B + Ring});
		}
	}
	for (int32 k = 1; k < Ring - 1; ++k)
	{
		M.I.Append({0, k, k + 1});
		M.I.Append({N * Ring, N * Ring + k + 1, N * Ring + k});
	}
	M.OrientOutward();
	return M;
}

struct FRCWingDef
{
	double Z, X, Area;
};

void RCAddSurface(FRCAircraftGeometry& G, FRCMesh&& Mesh, const FVector& PA, const FVector& Axis, ERCSurfaceDrive Drive, double Side, ERCMat Mat)
{
	FRCSurface S;
	S.Mesh = MoveTemp(Mesh);
	S.Mesh.Translate(-PA);
	S.Pivot = PA;
	S.Axis = Axis.GetSafeNormal();
	S.Drive = Drive;
	S.Side = Side;
	S.Material = Mat;
	G.Surfaces.Add(MoveTemp(S));
}

void RCBuildProp(FRCAircraftGeometry& G, const FRCAircraftSpec& S, const FVector& Pos, bool bPusher)
{
	G.PropPos = Pos;
	const double D = S.PropD > 0 ? S.PropD : 0.0;
	const double SpinnerR = FMath::Max(0.012, D * 0.11);
	const double Dir = bPusher ? -1.0 : 1.0;
	// smooth ogive spinner with a short back plate
	{
		TArray<FVector2D> Prof;
		const double H = SpinnerR * 2.3;
		Prof.Add(FVector2D(-0.25 * SpinnerR, 0.0));
		Prof.Add(FVector2D(-0.25 * SpinnerR, SpinnerR * 0.98));
		for (int32 i = 0; i <= 10; ++i)
		{
			const double T = static_cast<double>(i) / 10;
			Prof.Add(FVector2D(T * H, SpinnerR * FMath::Sqrt(FMath::Max(0.0, 1.0 - T * T)) * (1.0 - 0.15 * T)));
		}
		G.Spinner = RCLathe(Prof, 24);
		if (bPusher) G.Spinner.Scale(FVector(-1, 1, 1));
		G.Spinner.OrientOutward();
	}
	if (D <= 0) return;
	// two real blades: tapered, twisted to a pitch of about half the diameter
	for (int32 k = 0; k < 2; ++k)
	{
		FRCMesh B = RCBlade(SpinnerR * 0.7, D * 0.5, D, 0.5 * D);
		if (bPusher) B.Scale(FVector(-1, 1, 1));
		B.Rotate(FQuat(FVector(1, 0, 0), k * UE_DOUBLE_PI));
		B.OrientOutward();
		G.Blades[k] = MoveTemp(B);
	}
	// translucent blur disc in the y-z plane (two-sided material)
	constexpr int32 Seg = 48;
	G.Disc.P.Add(FVector::ZeroVector);
	G.Disc.UV.Add(FVector2D(0.5, 0.5));
	for (int32 s = 0; s <= Seg; ++s)
	{
		const double A = 2.0 * UE_DOUBLE_PI * s / Seg;
		G.Disc.P.Add(FVector(0, D * 0.5 * FMath::Cos(A), D * 0.5 * FMath::Sin(A)));
		G.Disc.UV.Add(FVector2D(0.5 + 0.5 * FMath::Cos(A), 0.5 + 0.5 * FMath::Sin(A)));
	}
	for (int32 s = 1; s <= Seg; ++s) G.Disc.I.Append({0, s, s + 1});
}

void RCBuildGear(FRCAircraftGeometry& G, const FRCAircraftSpec& S, double RMax)
{
	for (const FRCGearPoint& Gp : S.Wheels)
	{
		FRCWheelVisual W;
		W.Gear = Gp;
		W.Radius = FMath::Clamp(S.Span * 0.028, 0.022, 0.06);
		W.Top = Gp.bHinged ? Gp.Hinge0 : FVector(Gp.Pos.X, Gp.Pos.Y * 0.25, RMax * 0.5);
		G.Wheels.Add(W);
	}
}

void RCBuildConventional(FRCAircraftGeometry& G, const FRCAircraftSpec& S)
{
	const bool bGlider = S.Kind == ERCAircraftKind::Glider;
	const bool bBip = S.Kind == ERCAircraftKind::Biplane;
	const double B = S.Span;
	const double Mac = S.Chord;
	const double L = bGlider ? FMath::Max(0.55 * B, 5.2 * Mac) : bBip ? 0.78 * B : FMath::Max(0.82 * B, 4.6 * Mac);
	const double XLE = 0.3 * Mac; // wing leading edge ahead of the CG
	const double XNose = bGlider ? 0.36 * L : 0.27 * L;
	const double RMax = bGlider ? 0.045 * L : 0.072 * L;

	G.Parts.Add({RCFuselage(L, XNose, RMax,
	                        [bGlider](double T) {
		                        if (bGlider)
		                        {
			                        const double Pod = T < 0.38 ? FMath::Pow(FMath::Sin(FMath::Min(1.0, T / 0.12) * UE_DOUBLE_PI * 0.5), 0.8)
			                                                    : 1.0 - RCSmooth01((T - 0.38) / 0.62) * 0.72;
			                        const double R = FMath::Max(0.05, Pod);
			                        return FVector(R * 0.95, R * 1.05, T > 0.35 ? (T - 0.35) * -0.4 : 0.0);
		                        }
		                        const double Nose = FMath::Pow(FMath::Sin(FMath::Min(1.0, T / 0.18) * UE_DOUBLE_PI * 0.5), 0.55);
		                        const double Tail = 1.0 - RCSmooth01((T - 0.35) / 0.65) * 0.78;
		                        const double R = FMath::Max(0.05, FMath::Min(Nose, Tail));
		                        return FVector(R * 0.85, R * 1.1, T > 0.4 ? (T - 0.4) * -0.25 : 0.02);
	                        }),
	             ERCMat::Primary});

	// canopy
	// canopy (tinted glass) with a scale pilot inside: helmet and shoulders
	const FVector CanC = bGlider ? FVector(XNose - 0.17 * L, 0, -RMax * 0.7) : FVector(XLE - Mac * 0.3, 0, -RMax * 0.85);
	if (bGlider) G.Parts.Add({RCEllipsoid(FVector(0.14 * L, RMax * 0.75, RMax * 0.8), CanC), ERCMat::Canopy});
	else G.Parts.Add({RCEllipsoid(FVector(0.12 * L, RMax * 0.62, RMax * 0.7), CanC), ERCMat::Canopy});
	{
		const double HeadR = RMax * (bGlider ? 0.3 : 0.27);
		const FVector Head(CanC.X - (bGlider ? -0.02 : 0.015) * L, 0, CanC.Z - RMax * (bGlider ? 0.42 : 0.33));
		G.Parts.Add({RCEllipsoid(FVector(HeadR * 1.08, HeadR, HeadR * 1.05), Head), ERCMat::Pilot});
		G.Parts.Add({RCEllipsoid(FVector(HeadR * 0.9, HeadR * 1.7, HeadR * 0.75), Head + FVector(-HeadR * 0.3, 0, HeadR * 1.35)), ERCMat::Accent});
	}

	// wings
	const double Thick = bGlider ? 0.095 : bBip ? 0.11 : 0.13;
	const FRCAirfoil Sec = RCAirfoil(24, Thick, bGlider ? 0.025 : 0.0, 0.4);
	const double WingZ = bGlider ? -RMax * 0.9 : bBip ? -RMax * 1.6 : RMax * 0.45;
	TArray<FRCWingDef> Wings;
	if (bBip)
	{
		Wings.Add({-RMax * 1.9 - 0.12 * B, XLE + 0.08 * B, S.Area / 2});
		Wings.Add({RMax * 0.5, XLE - 0.03 * B, S.Area / 2});
	}
	else
	{
		Wings.Add({WingZ, XLE, S.Area});
	}
	for (const FRCWingDef& W : Wings)
	{
		const double Taper = bGlider ? 0.45 : bBip ? 0.95 : 0.7;
		const double Cr = 2.0 * W.Area / (B * (1.0 + Taper));
		const double Half = B / 2;
		const double Dihedral = bGlider ? 0.06 : bBip ? 0.02 : 0.035;
		auto Chord0 = [=](double Y) { return Cr * (1.0 - (1.0 - Taper) * FMath::Abs(Y) / Half); };
		// rounded tips: the chord falls away over the last ~15 % of the span
		auto Chord = [=](double Y) { return Chord0(Y) * RCTipRound(FMath::Abs(Y) / Half); };
		auto Le = [=](double Y) { return W.X - (bGlider ? 0.15 : 0.05) * (Cr - Chord0(Y)) - 0.3 * (Chord0(Y) - Chord(Y)); };
		auto Z = [=](double Y) { return W.Z - FMath::Abs(Y) * Dihedral - (bGlider ? FMath::Pow(FMath::Abs(Y) / Half, 3.0) * 0.04 * B : 0.0); };
		auto UvSpan = [=](double Y) { return (Y + Half) / B; };
		constexpr double HingeF = 0.74;
		const double AiL0 = bGlider ? 0.58 : 0.5, AiL1 = 0.95;
		for (const double Side : {-1.0, 1.0})
		{
			FRCPanelDef Main;
			Main.Y0 = Side < 0 ? -Half : 0.0;
			Main.Y1 = Side < 0 ? 0.0 : Half;
			Main.Chord = Chord;
			Main.Le = Le;
			Main.Z = Z;
			Main.Section = &Sec;
			Main.F0 = 0;
			Main.F1 = HingeF;
			Main.Stations = 40;
			Main.UvSpan = UvSpan;
			G.Parts.Add({RCPanel(Main), ERCMat::Wing});

			// trailing edge segments: fixed, flap, aileron (fraction of the half span)
			struct FSeg
			{
				double A, B;
				int32 Kind; // 0 fixed, 1 aileron, 2 flap
			};
			TArray<FSeg> Segs;
			if (S.bFlaps && !bBip) Segs = {{0.06, AiL0, 2}, {AiL0, AiL1, 1}, {0.0, 0.06, 0}, {AiL1, 1.0, 0}};
			else if (!S.bAileronDrivesRudder) Segs = {{0.0, AiL0, 0}, {AiL0, AiL1, 1}, {AiL1, 1.0, 0}};
			else Segs = {{0.0, 1.0, 0}};
			for (const FSeg& Sg : Segs)
			{
				const double Ya = Side * Sg.A * Half, Yb = Side * Sg.B * Half;
				FRCPanelDef Te = Main;
				Te.Y0 = FMath::Min(Ya, Yb);
				Te.Y1 = FMath::Max(Ya, Yb);
				Te.F0 = HingeF;
				Te.F1 = 1.0;
				Te.Stations = Sg.B > 0.9 ? 16 : 6; // the tip segment follows the rounding
				FRCMesh Mesh = RCPanel(Te);
				if (Sg.Kind == 0)
				{
					G.Parts.Add({MoveTemp(Mesh), ERCMat::Wing});
					continue;
				}
				const FVector PA(Le(Te.Y0) - HingeF * Chord(Te.Y0), Te.Y0, Z(Te.Y0));
				const FVector PB(Le(Te.Y1) - HingeF * Chord(Te.Y1), Te.Y1, Z(Te.Y1));
				RCAddSurface(G, MoveTemp(Mesh), PA, PB - PA, Sg.Kind == 1 ? ERCSurfaceDrive::Aileron : ERCSurfaceDrive::Flap, Side, ERCMat::Secondary);
			}
		}
	}
	if (bBip)
	{
		// interplane struts
		for (const double Side : {-1.0, 1.0})
		{
			for (const double Dx : {0.0, -0.6 * Mac})
			{
				const FVector Top(Wings[0].X - 0.25 * Mac + Dx + 0.06 * B, Side * 0.36 * B, Wings[0].Z + 0.36 * B * 0.02);
				const FVector Bot(Wings[1].X - 0.25 * Mac + Dx, Side * 0.36 * B, Wings[1].Z - 0.36 * B * 0.02);
				G.Parts.Add({RCRod(Top, Bot, 0.006 * B), ERCMat::Accent});
			}
		}
	}

	// tail
	const double XTail = XNose - L;
	const FRCAirfoil TailSec = RCAirfoil(14, 0.08, 0, 0.4);
	const double HsSpan = bGlider ? 0.2 * B : 0.36 * B;
	const double HsArea = S.Area * (bGlider ? 0.1 : 0.2);
	const double HsC = HsArea / HsSpan;
	const bool bTTail = bGlider;
	const double VsH = bGlider ? 0.12 * B : 0.16 * B;
	const double VsC = bGlider ? 1.35 * HsC : 1.15 * HsC;
	const double HsZ = bTTail ? -VsH * 0.95 - RMax * 0.3 : -RMax * 0.25;
	const double HsLE = XTail + HsC * (bTTail ? 1.25 : 1.1);
	constexpr double Hinge = 0.62;
	FRCPanelDef Hs;
	Hs.Chord = [=](double Y) { return HsC * (1.0 - 0.25 * FMath::Abs(Y) / (HsSpan / 2)) * RCTipRound(FMath::Abs(Y) / (HsSpan / 2)); };
	Hs.Le = [=](double Y) {
		const double C0 = HsC * (1.0 - 0.25 * FMath::Abs(Y) / (HsSpan / 2));
		return HsLE - 0.15 * (HsC - C0) - 0.3 * (C0 - C0 * RCTipRound(FMath::Abs(Y) / (HsSpan / 2)));
	};
	Hs.Z = [=](double) { return HsZ; };
	Hs.Section = &TailSec;
	Hs.UvSpan = [=](double Y) { return (Y + HsSpan / 2) / HsSpan; };
	for (const double Side : {-1.0, 1.0})
	{
		FRCPanelDef P = Hs;
		P.Y0 = Side < 0 ? -HsSpan / 2 : 0.0;
		P.Y1 = Side < 0 ? 0.0 : HsSpan / 2;
		P.F0 = 0;
		P.F1 = Hinge;
		P.Stations = 16;
		G.Parts.Add({RCPanel(P), ERCMat::Wing});
	}
	{
		FRCPanelDef P = Hs;
		P.Y0 = -HsSpan / 2;
		P.Y1 = HsSpan / 2;
		P.F0 = Hinge;
		P.F1 = 1;
		P.Stations = 20;
		RCAddSurface(G, RCPanel(P), FVector(HsLE - Hinge * HsC, 0, HsZ), FVector(0, 1, 0), ERCSurfaceDrive::Elevator, 1, ERCMat::Secondary);
	}
	// fin: built as a panel in x-y, then stood up into the x-z plane
	auto Fin = [&](double F0, double F1) {
		FRCPanelDef P;
		P.Y0 = 0;
		P.Y1 = VsH;
		P.Chord = [=](double H) { return VsC * (1.0 - 0.45 * H / VsH) * RCTipRound(H / VsH); };
		P.Le = [=](double H) { return XTail + VsC * 1.05 - 0.35 * (VsC - VsC * (1.0 - 0.45 * H / VsH)); };
		P.Z = [](double) { return 0.0; };
		P.Section = &TailSec;
		P.F0 = F0;
		P.F1 = F1;
		P.Stations = 8;
		P.UvSpan = [=](double H) { return H / VsH; };
		FRCMesh M = RCPanel(P);
		for (FVector& V : M.P) V = FVector(V.X, V.Z, -V.Y - RMax * 0.35);
		M.OrientOutward();
		return M;
	};
	G.Parts.Add({Fin(0, Hinge), ERCMat::Wing});
	{
		const double Top = -VsH - RMax * 0.35;
		const double Xr = XTail + VsC * 1.05 - Hinge * VsC;
		const double Xt = XTail + VsC * 1.05 - 0.35 * (VsC - VsC * 0.55) - Hinge * VsC * 0.55;
		const FVector PA(Xr, 0, -RMax * 0.35);
		const FVector PB(Xt, 0, Top);
		RCAddSurface(G, Fin(Hinge, 1), PA, PB - PA, ERCSurfaceDrive::Rudder, 1, ERCMat::Secondary);
	}
	G.TailPoint = FVector(XTail, 0, 0);

	RCBuildProp(G, S, FVector(XNose + 0.01, 0, bGlider ? 0.0 : 0.02 * L), false);
	RCBuildGear(G, S, RMax);
}

void RCBuildFlyingWing(FRCAircraftGeometry& G, const FRCAircraftSpec& S)
{
	const double B = S.Span;
	constexpr double Taper = 0.42;
	const double Half = B / 2;
	const double Cr = 2.0 * S.Area / (B * (1.0 + Taper));
	constexpr double Sweep = 0.55; // tan of the leading edge sweep
	auto Chord = [=](double Y) { return Cr * (1.0 - (1.0 - Taper) * FMath::Abs(Y) / Half) * FMath::Max(0.5, RCTipRound(FMath::Abs(Y) / Half)); };
	auto Le = [=](double Y) { return 0.45 * Cr - FMath::Abs(Y) * Sweep; };
	auto Z = [](double Y) { return -FMath::Abs(Y) * 0.02; };
	auto UvSpan = [=](double Y) { return (Y + Half) / B; };
	const FRCAirfoil Sec = RCAirfoil(24, 0.1, 0.012, 0.3);
	constexpr double HingeF = 0.78;
	for (const double Side : {-1.0, 1.0})
	{
		FRCPanelDef Main;
		Main.Y0 = Side < 0 ? -Half : 0.0;
		Main.Y1 = Side < 0 ? 0.0 : Half;
		Main.Chord = Chord;
		Main.Le = Le;
		Main.Z = Z;
		Main.Section = &Sec;
		Main.F0 = 0;
		Main.F1 = HingeF;
		Main.Stations = 32;
		Main.UvSpan = UvSpan;
		G.Parts.Add({RCPanel(Main), ERCMat::Wing});
		// fixed trailing edge at the root and the tip
		for (const FVector2D& R : {FVector2D(0.0, 0.12), FVector2D(0.93, 1.0)})
		{
			FRCPanelDef P = Main;
			const double A = Side * R.X * Half, C = Side * R.Y * Half;
			P.Y0 = FMath::Min(A, C);
			P.Y1 = FMath::Max(A, C);
			P.F0 = HingeF;
			P.F1 = 1;
			P.Stations = R.X > 0.5 ? 8 : 3;
			G.Parts.Add({RCPanel(P), ERCMat::Wing});
		}
		// elevon
		FRCPanelDef P = Main;
		const double Ya = Side * 0.12 * Half, Yb = Side * 0.93 * Half;
		P.Y0 = FMath::Min(Ya, Yb);
		P.Y1 = FMath::Max(Ya, Yb);
		P.F0 = HingeF;
		P.F1 = 1;
		P.Stations = 10;
		const FVector PA(Le(P.Y0) - HingeF * Chord(P.Y0), P.Y0, Z(P.Y0));
		const FVector PB(Le(P.Y1) - HingeF * Chord(P.Y1), P.Y1, Z(P.Y1));
		RCAddSurface(G, RCPanel(P), PA, PB - PA, ERCSurfaceDrive::Elevon, Side, ERCMat::Secondary);
		// winglet
		FRCMesh Wl = RCBox(FVector(Chord(Half) * 0.45, 0.003 * B, 0.055 * B));
		Wl.Rotate(FQuat(FVector(1, 0, 0), Side * 0.08));
		Wl.Translate(FVector(Le(Half) - Chord(Half) * 0.5, Side * Half, Z(Half) - 0.05 * B));
		G.Parts.Add({MoveTemp(Wl), ERCMat::Secondary});
	}
	// centre pod
	G.Parts.Add({RCFuselage(0.75 * Cr, 0.6 * Cr, 0.06 * Cr,
	                        [](double T) {
		                        const double R = FMath::Max(0.05, FMath::Min(FMath::Pow(FMath::Sin(FMath::Min(1.0, T / 0.25) * UE_DOUBLE_PI * 0.5), 0.6),
		                                                                     1.0 - RCSmooth01((T - 0.5) / 0.5) * 0.7));
		                        return FVector(R, R, -0.6);
	                        }),
	             ERCMat::Accent});
	G.TailPoint = FVector(Le(0) - Cr, 0, 0);
	RCBuildProp(G, S, FVector(Le(0) - Cr - 0.01, 0, -0.02 * B), true);
}
} // namespace

// ------------------------------------------------------------------ FRCMesh

void FRCMesh::Append(const FRCMesh& O)
{
	const int32 Base = P.Num();
	P.Append(O.P);
	UV.Append(O.UV);
	I.Reserve(I.Num() + O.I.Num());
	for (int32 Idx : O.I) I.Add(Base + Idx);
}

void FRCMesh::Translate(const FVector& D)
{
	for (FVector& V : P) V += D;
}

void FRCMesh::Rotate(const FQuat& Q)
{
	for (FVector& V : P) V = Q.RotateVector(V);
}

void FRCMesh::Scale(const FVector& S)
{
	for (FVector& V : P) V *= S;
}

void FRCMesh::OrientOutward()
{
	double Vol = 0;
	for (int32 t = 0; t + 2 < I.Num(); t += 3)
	{
		Vol += FVector::DotProduct(P[I[t]], FVector::CrossProduct(P[I[t + 1]], P[I[t + 2]]));
	}
	if (Vol < 0)
	{
		for (int32 t = 0; t + 2 < I.Num(); t += 3) Swap(I[t + 1], I[t + 2]);
	}
}

TArray<FVector> FRCMesh::Normals() const
{
	TArray<FVector> N;
	N.SetNumZeroed(P.Num());
	for (int32 t = 0; t + 2 < I.Num(); t += 3)
	{
		const FVector& A = P[I[t]];
		const FVector Fn = FVector::CrossProduct(P[I[t + 1]] - A, P[I[t + 2]] - A);
		N[I[t]] += Fn;
		N[I[t + 1]] += Fn;
		N[I[t + 2]] += Fn;
	}
	for (FVector& V : N) V = V.GetSafeNormal(UE_SMALL_NUMBER, FVector(0, 0, -1));
	return N;
}

// ------------------------------------------------------------------ public

FRCAircraftGeometry BuildAircraftGeometry(const FRCAircraftSpec& Spec)
{
	static const uint32 Palettes[8][3] = {
		{0xf4f4f0, 0xd7261e, 0x1b1f2a}, {0xffd31a, 0x111216, 0xf4f4f0}, {0xf4f4f0, 0x1f58c9, 0xe23b2e}, {0xff7a1a, 0x2a2e36, 0xf4f4f0},
		{0x2f8f4e, 0xf4f4f0, 0x111216}, {0xf4f4f0, 0x7b2fbf, 0x16c1d6}, {0xd9dde2, 0x0e7c86, 0xffb000}, {0xe8382d, 0xf4f4f0, 0x1a1a1a},
	};
	FRCAircraftGeometry G;
	const uint32* Pal = Palettes[Spec.Seed % 8];
	for (int32 k = 0; k < 3; ++k) G.Palette[k] = RCHexColor(Pal[k]);
	G.PropD = Spec.PropD;
	if (Spec.Kind == ERCAircraftKind::Wing) RCBuildFlyingWing(G, Spec);
	else RCBuildConventional(G, Spec);

	// unit tyre (radius 1, width 0.6 along y) and unit strut (radius 1, length 1 along x)
	{
		// rounded balloon tyre with a recessed hub (radius 1, width 0.6 along y)
		TArray<FVector2D> Prof;
		Prof.Add(FVector2D(-0.24, 0.0));
		Prof.Add(FVector2D(-0.24, 0.42));
		Prof.Add(FVector2D(-0.27, 0.48));
		for (int32 i = 0; i <= 12; ++i)
		{
			const double A = UE_DOUBLE_PI * (static_cast<double>(i) / 12 - 0.5); // -90 .. 90 deg around the tread
			Prof.Add(FVector2D(0.3 * FMath::Sin(A), 0.74 + 0.26 * FMath::Cos(A)));
		}
		Prof.Add(FVector2D(0.27, 0.48));
		Prof.Add(FVector2D(0.24, 0.42));
		Prof.Add(FVector2D(0.24, 0.0));
		G.Tyre = RCLathe(Prof, 28);
		G.Tyre.Rotate(FQuat(FVector(0, 0, 1), UE_DOUBLE_PI * 0.5));
		G.Tyre.OrientOutward();
	}
	G.Strut = RCUnitCylinderX(8);
	return G;
}

double RCSurfaceAngle(const FRCSurface& S, const crrc::SimInputs& In, bool bAileronDrivesRudder)
{
	switch (S.Drive)
	{
	// right aileron (side +1) goes up for right roll -> trailing edge up
	case ERCSurfaceDrive::Aileron: return -S.Side * In.aileron * 0.6 - In.spoiler * 0.35;
	case ERCSurfaceDrive::Flap: return In.flap * 0.6 + In.spoiler * 0.8;
	// positive elevator (push) -> trailing edge down
	case ERCSurfaceDrive::Elevator: return In.elevator * 0.7;
	// positive rudder (CRRCSim: yaw left) -> trailing edge left
	case ERCSurfaceDrive::Rudder: return -(bAileronDrivesRudder ? -In.aileron : In.rudder) * 0.7;
	case ERCSurfaceDrive::Elevon: return -S.Side * In.aileron * 0.6 + In.elevator * 0.6;
	default: return 0;
	}
}

void RCMeshToUE(const FRCMesh& M, TArray<FVector>& OutPos, TArray<FVector>& OutNormals, TArray<FVector2D>& OutUV, TArray<int32>& OutIdx)
{
	const TArray<FVector> N = M.Normals();
	OutPos.SetNum(M.P.Num());
	OutNormals.SetNum(M.P.Num());
	for (int32 i = 0; i < M.P.Num(); ++i)
	{
		OutPos[i] = RCBodyToUE(M.P[i]);
		OutNormals[i] = FVector(N[i].X, N[i].Y, -N[i].Z);
	}
	OutUV = M.UV;
	OutIdx = M.I;
	// The z mirror between body axes and Unreal turns outward-wound triangles
	// into Unreal's front-face winding, so indices are kept as they are.
	if (GRCFlipWinding)
	{
		for (int32 t = 0; t + 2 < OutIdx.Num(); t += 3) Swap(OutIdx[t + 1], OutIdx[t + 2]);
	}
}
