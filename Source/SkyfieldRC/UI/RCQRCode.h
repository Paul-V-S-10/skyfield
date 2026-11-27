// Skyfield RC - a small QR code encoder (byte mode, error correction level M, versions 1-10:
// up to 213 bytes) for the phone controller's address. Plain C++ (no Unreal types) so it can be
// tested on its own (Tools/QRTest). Follows ISO/IEC 18004 the way Project Nayuki's reference
// implementation lays it out.
#pragma once

#include <string>
#include <vector>

namespace rcqr
{
/** Size x Size modules, row-major, true = dark (no quiet zone). False when Text is too long. */
bool Encode(const std::string& Text, std::vector<bool>& Modules, int& Size);

/** Reed-Solomon error correction bytes of Data (exposed for the test). */
std::vector<unsigned char> ReedSolomon(const std::vector<unsigned char>& Data, int EccLen);
} // namespace rcqr
