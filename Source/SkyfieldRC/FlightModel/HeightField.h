// Skyfield RC - terrain height queries for the flight model, read from the
// exported landscape heightmap (Content/Raw/Valley_Heightmap.r16).
//
// The heightmap is the same data imported as the Unreal landscape, and
// heights are interpolated over the same triangles, so wheels touch the
// rendered ground exactly. Engine independent (plain C++17).
#pragma once

#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace crrc
{
class HeightField
{
public:
	int size = 0;            ///< vertices per side
	double spacingM = 1.5;   ///< metres between vertices
	double zScale = 150.0;   ///< Unreal landscape Z scale
	double originNorthM = 0; ///< north coordinate of column 0
	double originEastM = 0;  ///< east coordinate of row 0
	double waterLevelM = -1e9;

	/** Loads raw little-endian uint16 samples (column -> north, row -> east). */
	bool Load(const std::vector<std::uint8_t>& Bytes, int Size, double SpacingM, double ZScale)
	{
		if (Size < 2 || Bytes.size() < static_cast<size_t>(Size) * Size * 2) return false;
		size = Size;
		spacingM = SpacingM;
		zScale = ZScale;
		const double Half = (Size - 1) * 0.5 * SpacingM;
		originNorthM = -Half;
		originEastM = -Half;
		heights.resize(static_cast<size_t>(Size) * Size);
		for (size_t i = 0; i < heights.size(); ++i)
		{
			const unsigned V = static_cast<unsigned>(Bytes[2 * i]) | (static_cast<unsigned>(Bytes[2 * i + 1]) << 8);
			heights[i] = static_cast<float>((static_cast<double>(V) - 32768.0) * zScale / 128.0 / 100.0);
		}
		return true;
	}

	bool IsValid() const { return size > 1; }

	/** Raw vertex height (m); column = north index, row = east index. */
	double Vertex(int Col, int Row) const
	{
		Col = Col < 0 ? 0 : (Col >= size ? size - 1 : Col);
		Row = Row < 0 ? 0 : (Row >= size ? size - 1 : Row);
		return heights[static_cast<size_t>(Row) * size + Col];
	}

	/**
	 * Ground height (m) at north/east (m). Unreal landscapes split each quad
	 * along the diagonal from (0,0) to (1,1) in component space.
	 */
	double HeightAtM(double NorthM, double EastM) const
	{
		if (!IsValid()) return 0.0;
		const double Gx = (NorthM - originNorthM) / spacingM;
		const double Gy = (EastM - originEastM) / spacingM;
		int I = static_cast<int>(std::floor(Gx));
		int J = static_cast<int>(std::floor(Gy));
		I = I < 0 ? 0 : (I > size - 2 ? size - 2 : I);
		J = J < 0 ? 0 : (J > size - 2 ? size - 2 : J);
		double Fx = Gx - I, Fy = Gy - J;
		Fx = Fx < 0 ? 0 : (Fx > 1 ? 1 : Fx);
		Fy = Fy < 0 ? 0 : (Fy > 1 ? 1 : Fy);
		const double H00 = Vertex(I, J), H10 = Vertex(I + 1, J), H01 = Vertex(I, J + 1), H11 = Vertex(I + 1, J + 1);
		double H;
		if (Fx >= Fy) H = H00 + (H10 - H00) * Fx + (H11 - H10) * Fy;
		else H = H00 + (H01 - H00) * Fy + (H11 - H01) * Fx;
		return H > waterLevelM ? H : waterLevelM;
	}

	/** Same in the flight model's units (ft), NED north/east. */
	double HeightAtFt(double NorthFt, double EastFt) const
	{
		constexpr double FtToM = 0.3048;
		return HeightAtM(NorthFt * FtToM, EastFt * FtToM) / FtToM;
	}

private:
	std::vector<float> heights;
};
} // namespace crrc
