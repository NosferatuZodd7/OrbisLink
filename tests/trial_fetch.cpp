// SPDX-License-Identifier: AGPL-3.0-or-later
// Trial only: downloads the converter with the app's own code.
#include "orbislink/pkg/ps5_converter.h"
#include <cstdio>
#include <chrono>
using namespace orbislink;
int main(int, char **argv) {
	std::string why; int64_t last = 0; int calls = 0;
	const auto t = std::chrono::steady_clock::now();
	const bool ok = fetchConverter(argv[1], converterReleases().front(), [&](int64_t d, int64_t) { last = d; ++calls; return true; }, &why);
	std::printf("ok=%d why='%s' bytes=%lld calls=%d %.1f s intact=%d\n", ok, why.c_str(), (long long)last, calls,
		std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count(), converterFile(converterPath(argv[1], converterReleases().front()), converterReleases().front()) == ConverterFile::Right);
}
