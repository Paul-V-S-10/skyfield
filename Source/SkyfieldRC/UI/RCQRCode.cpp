#include "UI/RCQRCode.h"

#include <algorithm>
#include <cstdint>
#include <cstdlib>

namespace rcqr
{
namespace
{
// error correction level M, by version (index 0 unused)
const int GEccPerBlock[11] = {-1, 10, 16, 26, 18, 24, 16, 18, 22, 22, 26};
const int GNumBlocks[11] = {-1, 1, 1, 1, 2, 2, 4, 4, 4, 5, 5};

/** Modules that hold data and error correction bits. */
int RawModules(int Ver)
{
	int R = (16 * Ver + 128) * Ver + 64;
	if (Ver >= 2)
	{
		const int NumAlign = Ver / 7 + 2;
		R -= (25 * NumAlign - 10) * NumAlign - 55;
		if (Ver >= 7) R -= 36;
	}
	return R;
}

int DataCodewords(int Ver) { return RawModules(Ver) / 8 - GEccPerBlock[Ver] * GNumBlocks[Ver]; }

/** GF(2^8) product, modulo x^8 + x^4 + x^3 + x^2 + 1. */
uint8_t Mul(uint8_t X, uint8_t Y)
{
	int Z = 0;
	for (int i = 7; i >= 0; --i)
	{
		Z = (Z << 1) ^ ((Z >> 7) * 0x11D);
		Z ^= ((Y >> i) & 1) * X;
	}
	return static_cast<uint8_t>(Z);
}

std::vector<uint8_t> Divisor(int Degree)
{
	std::vector<uint8_t> R(Degree, 0);
	R[Degree - 1] = 1;
	uint8_t Root = 1;
	for (int i = 0; i < Degree; ++i)
	{
		for (size_t j = 0; j < R.size(); ++j)
		{
			R[j] = Mul(R[j], Root);
			if (j + 1 < R.size()) R[j] ^= R[j + 1];
		}
		Root = Mul(Root, 0x02);
	}
	return R;
}

std::vector<uint8_t> Remainder(const std::vector<uint8_t>& Data, const std::vector<uint8_t>& Div)
{
	std::vector<uint8_t> R(Div.size(), 0);
	for (uint8_t B : Data)
	{
		const uint8_t F = B ^ R[0];
		R.erase(R.begin());
		R.push_back(0);
		for (size_t i = 0; i < R.size(); ++i) R[i] ^= Mul(Div[i], F);
	}
	return R;
}

struct FGrid
{
	int N;
	std::vector<bool> M;  // dark
	std::vector<bool> Fn; // function pattern (not data)
	explicit FGrid(int InN) : N(InN), M(InN * InN, false), Fn(InN * InN, false) {}
	void Set(int X, int Y, bool Dark)
	{
		M[Y * N + X] = Dark;
		Fn[Y * N + X] = true;
	}
	bool Get(int X, int Y) const { return M[Y * N + X]; }
};

bool Bit(long X, int i) { return ((X >> i) & 1) != 0; }

void DrawFinder(FGrid& G, int X, int Y)
{
	for (int Dy = -4; Dy <= 4; ++Dy)
		for (int Dx = -4; Dx <= 4; ++Dx)
		{
			const int D = std::max(std::abs(Dx), std::abs(Dy));
			const int Xx = X + Dx, Yy = Y + Dy;
			if (Xx >= 0 && Xx < G.N && Yy >= 0 && Yy < G.N) G.Set(Xx, Yy, D != 2 && D != 4);
		}
}

void DrawAlignment(FGrid& G, int X, int Y)
{
	for (int Dy = -2; Dy <= 2; ++Dy)
		for (int Dx = -2; Dx <= 2; ++Dx) G.Set(X + Dx, Y + Dy, std::max(std::abs(Dx), std::abs(Dy)) != 1);
}

std::vector<int> AlignmentPositions(int Ver, int N)
{
	if (Ver == 1) return {};
	const int NumAlign = Ver / 7 + 2;
	const int Step = (Ver * 4 + NumAlign * 2 + 1) / (NumAlign * 2 - 2) * 2;
	std::vector<int> R;
	for (int i = 0, Pos = N - 7; i < NumAlign - 1; ++i, Pos -= Step) R.insert(R.begin(), Pos);
	R.insert(R.begin(), 6);
	return R;
}

void DrawFormat(FGrid& G, int Mask)
{
	const int Data = (0 << 3) | Mask; // level M = 0b00
	int Rem = Data;
	for (int i = 0; i < 10; ++i) Rem = (Rem << 1) ^ ((Rem >> 9) * 0x537);
	const int Bits = ((Data << 10) | Rem) ^ 0x5412;
	const int N = G.N;
	for (int i = 0; i <= 5; ++i) G.Set(8, i, Bit(Bits, i));
	G.Set(8, 7, Bit(Bits, 6));
	G.Set(8, 8, Bit(Bits, 7));
	G.Set(7, 8, Bit(Bits, 8));
	for (int i = 9; i < 15; ++i) G.Set(14 - i, 8, Bit(Bits, i));
	for (int i = 0; i < 8; ++i) G.Set(N - 1 - i, 8, Bit(Bits, i));
	for (int i = 8; i < 15; ++i) G.Set(8, N - 15 + i, Bit(Bits, i));
	G.Set(8, N - 8, true); // the dark module
}

void DrawVersion(FGrid& G, int Ver)
{
	if (Ver < 7) return;
	int Rem = Ver;
	for (int i = 0; i < 12; ++i) Rem = (Rem << 1) ^ ((Rem >> 11) * 0x1F25);
	const long Bits = (static_cast<long>(Ver) << 12) | Rem;
	for (int i = 0; i < 18; ++i)
	{
		const bool B = Bit(Bits, i);
		const int A = G.N - 11 + i % 3, C = i / 3;
		G.Set(A, C, B);
		G.Set(C, A, B);
	}
}

bool MaskBit(int Mask, int X, int Y)
{
	switch (Mask)
	{
	case 0: return (X + Y) % 2 == 0;
	case 1: return Y % 2 == 0;
	case 2: return X % 3 == 0;
	case 3: return (X + Y) % 3 == 0;
	case 4: return (X / 3 + Y / 2) % 2 == 0;
	case 5: return X * Y % 2 + X * Y % 3 == 0;
	case 6: return (X * Y % 2 + X * Y % 3) % 2 == 0;
	default: return ((X + Y) % 2 + X * Y % 3) % 2 == 0;
	}
}

long Penalty(const FGrid& G)
{
	const int N = G.N;
	long P = 0;
	// runs of five or more in a row / column
	for (int Pass = 0; Pass < 2; ++Pass)
		for (int A = 0; A < N; ++A)
		{
			int Run = 1;
			for (int B = 1; B <= N; ++B)
			{
				const bool Same = B < N && (Pass == 0 ? G.Get(B, A) == G.Get(B - 1, A) : G.Get(A, B) == G.Get(A, B - 1));
				if (Same) ++Run;
				else
				{
					if (Run >= 5) P += 3 + (Run - 5);
					Run = 1;
				}
			}
		}
	// 2 x 2 blocks
	for (int Y = 0; Y + 1 < N; ++Y)
		for (int X = 0; X + 1 < N; ++X)
		{
			const bool C = G.Get(X, Y);
			if (C == G.Get(X + 1, Y) && C == G.Get(X, Y + 1) && C == G.Get(X + 1, Y + 1)) P += 3;
		}
	// finder-like 1:1:3:1:1 with four light modules on one side
	static const bool PatA[11] = {1, 0, 1, 1, 1, 0, 1, 0, 0, 0, 0};
	static const bool PatB[11] = {0, 0, 0, 0, 1, 0, 1, 1, 1, 0, 1};
	for (int Pass = 0; Pass < 2; ++Pass)
		for (int A = 0; A < N; ++A)
			for (int B = 0; B + 11 <= N; ++B)
			{
				bool MA = true, MB = true;
				for (int k = 0; k < 11; ++k)
				{
					const bool V = Pass == 0 ? G.Get(B + k, A) : G.Get(A, B + k);
					MA = MA && V == PatA[k];
					MB = MB && V == PatB[k];
				}
				if (MA) P += 40;
				if (MB) P += 40;
			}
	// dark / light balance
	long Dark = 0;
	for (bool D : G.M) Dark += D ? 1 : 0;
	const long Total = static_cast<long>(N) * N;
	const long K = (std::labs(Dark * 20 - Total * 10) + Total - 1) / Total - 1;
	return P + K * 10;
}
} // namespace

std::vector<unsigned char> ReedSolomon(const std::vector<unsigned char>& Data, int EccLen)
{
	const std::vector<uint8_t> D(Data.begin(), Data.end());
	const std::vector<uint8_t> R = Remainder(D, Divisor(EccLen));
	return std::vector<unsigned char>(R.begin(), R.end());
}

bool Encode(const std::string& Text, std::vector<bool>& Modules, int& Size)
{
	const size_t Len = Text.size();
	int Ver = 0;
	for (int V = 1; V <= 10; ++V)
	{
		const int CountBits = V <= 9 ? 8 : 16;
		if (Len < (static_cast<size_t>(1) << CountBits) &&4 + CountBits + 8 * static_cast<long>(Len) <= DataCodewords(V) * 8L)
		{
			Ver = V;
			break;
		}
	}
	if (Ver == 0) return false;

	// the bit stream: byte mode, count, bytes, terminator, padding
	std::vector<bool> Bits;
	auto Put = [&Bits](unsigned long Val, int N) {
		for (int i = N - 1; i >= 0; --i) Bits.push_back(((Val >> i) & 1) != 0);
	};
	Put(0x4, 4);
	Put(static_cast<unsigned long>(Len), Ver <= 9 ? 8 : 16);
	for (unsigned char C : Text) Put(C, 8);
	const size_t Cap = static_cast<size_t>(DataCodewords(Ver)) * 8;
	Put(0, static_cast<int>(std::min<size_t>(4, Cap - Bits.size())));
	Put(0, static_cast<int>((8 - Bits.size() % 8) % 8));
	for (unsigned long Pad = 0xEC; Bits.size() < Cap; Pad ^= 0xEC ^ 0x11) Put(Pad, 8);
	std::vector<uint8_t> Data(Bits.size() / 8, 0);
	for (size_t i = 0; i < Bits.size(); ++i) Data[i >> 3] |= static_cast<uint8_t>(Bits[i] ? 1 : 0) << (7 - (i & 7));

	// blocks with their error correction, interleaved
	const int NumBlocks = GNumBlocks[Ver], Ecc = GEccPerBlock[Ver], Raw = RawModules(Ver) / 8;
	const int NumShort = NumBlocks - Raw % NumBlocks;
	const int ShortLen = Raw / NumBlocks;
	const std::vector<uint8_t> Div = Divisor(Ecc);
	std::vector<std::vector<uint8_t>> Blocks;
	for (int i = 0, k = 0; i < NumBlocks; ++i)
	{
		const int DLen = ShortLen - Ecc + (i < NumShort ? 0 : 1);
		std::vector<uint8_t> Dat(Data.begin() + k, Data.begin() + k + DLen);
		k += DLen;
		const std::vector<uint8_t> E = Remainder(Dat, Div);
		if (i < NumShort) Dat.push_back(0);
		Dat.insert(Dat.end(), E.begin(), E.end());
		Blocks.push_back(Dat);
	}
	std::vector<uint8_t> Words;
	for (size_t i = 0; i < Blocks[0].size(); ++i)
		for (int j = 0; j < NumBlocks; ++j)
		{
			if (i != static_cast<size_t>(ShortLen - Ecc) || j >= NumShort) Words.push_back(Blocks[j][i]);
		}

	// function patterns, then the data in the zigzag
	const int N = Ver * 4 + 17;
	FGrid G(N);
	for (int i = 0; i < N; ++i)
	{
		G.Set(6, i, i % 2 == 0);
		G.Set(i, 6, i % 2 == 0);
	}
	DrawFinder(G, 3, 3);
	DrawFinder(G, N - 4, 3);
	DrawFinder(G, 3, N - 4);
	const std::vector<int> Al = AlignmentPositions(Ver, N);
	const int NA = static_cast<int>(Al.size());
	for (int i = 0; i < NA; ++i)
		for (int j = 0; j < NA; ++j)
		{
			if ((i == 0 && j == 0) || (i == 0 && j == NA - 1) || (i == NA - 1 && j == 0)) continue;
			DrawAlignment(G, Al[i], Al[j]);
		}
	DrawFormat(G, 0); // reserves the format areas
	DrawVersion(G, Ver);

	size_t Bi = 0;
	for (int Right = N - 1; Right >= 1; Right -= 2)
	{
		if (Right == 6) Right = 5;
		for (int V = 0; V < N; ++V)
			for (int j = 0; j < 2; ++j)
			{
				const int X = Right - j;
				const bool Up = ((Right + 1) & 2) == 0;
				const int Y = Up ? N - 1 - V : V;
				if (!G.Fn[Y * N + X] && Bi < Words.size() * 8)
				{
					G.M[Y * N + X] = ((Words[Bi >> 3] >> (7 - (Bi & 7))) & 1) != 0;
					++Bi;
				}
			}
	}

	// the mask with the lowest penalty
	long Best = -1;
	FGrid Out = G;
	for (int Mask = 0; Mask < 8; ++Mask)
	{
		FGrid T = G;
		for (int Y = 0; Y < N; ++Y)
			for (int X = 0; X < N; ++X)
			{
				if (!T.Fn[Y * N + X] && MaskBit(Mask, X, Y)) T.M[Y * N + X] = !T.M[Y * N + X];
			}
		DrawFormat(T, Mask);
		const long P = Penalty(T);
		if (Best < 0 || P < Best)
		{
			Best = P;
			Out = T;
		}
	}
	Modules = Out.M;
	Size = N;
	return true;
}
} // namespace rcqr
