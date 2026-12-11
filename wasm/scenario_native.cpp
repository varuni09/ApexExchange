// Native side of the native-vs-WebAssembly comparison: prints one line per seeded scenario.
#include <cstdio>
extern "C" const char* apex_run_scenario(double seed, double ops);
int main() {
    const double seeds[] = {1, 42, 2024, 123456789};
    const double ops[] = {1000, 100000, 500000};
    for (double s : seeds)
        for (double n : ops) std::printf("%s\n", apex_run_scenario(s, n));
    return 0;
}
