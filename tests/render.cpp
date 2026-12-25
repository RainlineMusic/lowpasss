#include "LowCut.h"
#include <iostream>
#include <cstdlib>
int main(int argc, char **argv) {
    if (argc != 3)
        return 1;
    lowpasss::LowCut cut;
    cut.prepare(std::atof(argv[1]));
    auto hz = (float)std::atof(argv[2]);
    int n = 0;
    lowpasss::Pair x;
    auto run = [&](auto input) {
        auto y = cut.next(input, hz, false);
        if (n++ >= cut.latency())
            std::cout.write((char *)&y, sizeof(y));
    };
    while (std::cin.read((char *)&x, sizeof(x)))
        run(x);
    for (int i = 0; i < cut.latency(); ++i)
        run(lowpasss::Pair{});
}
