// Skyfield RC - QR encoder test: a known Reed-Solomon vector, then prints QR codes as rows of 0/1
// for qr_check.py, which decodes them independently (format, mask, blocks, error correction, text).
// Build (any C++17 compiler), from this folder:
//   cl /std:c++17 /O2 /EHsc /I..\..\Source\SkyfieldRC QRTest.cpp ..\..\Source\SkyfieldRC\UI\RCQRCode.cpp
//   QRTest.exe > codes.txt && python qr_check.py codes.txt
#include "UI/RCQRCode.h"

#include <cstdio>

int main()
{
	// "HELLO WORLD", version 1-M (thonky.com QR tutorial): data codewords -> 10 error correction codewords
	const std::vector<unsigned char> Data = {32, 91, 11, 120, 209, 114, 220, 77, 67, 64, 236, 17, 236, 17, 236, 17};
	const std::vector<unsigned char> Want = {196, 35, 39, 119, 235, 215, 231, 226, 93, 23};
	if (rcqr::ReedSolomon(Data, 10) != Want)
	{
		std::printf("FAIL reed-solomon\n");
		return 1;
	}
	std::fprintf(stderr, "reed-solomon ok\n");
	const char* Texts[] = {"http://172.18.59.174:8650", "http://192.168.42.129:8650/", "http://10.0.0.5:8651",
	                       "http://localhost:8650", "A", "http://192.168.100.200:8650/?with=a-much-longer-address-to-reach-a-bigger-version-of-the-code-0123456789",
	                       "http://192.168.100.200:8650/?with=a-much-longer-address-to-reach-version-seven-or-more-so-that-the-version-information-blocks-are-tested-too-abcdefghijklmnopqrstuvwxyz"};
	for (const char* T : Texts)
	{
		std::vector<bool> M;
		int N = 0;
		if (!rcqr::Encode(T, M, N))
		{
			std::printf("FAIL encode %s\n", T);
			return 1;
		}
		std::printf("TEXT %s\n", T);
		for (int y = 0; y < N; ++y)
		{
			for (int x = 0; x < N; ++x) std::putchar(M[y * N + x] ? '1' : '0');
			std::putchar('\n');
		}
		std::printf("END\n");
	}
	return 0;
}
