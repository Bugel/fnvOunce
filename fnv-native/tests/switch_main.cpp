// Switch 2 homebrew entry: runs the unit tests and the vector program, writing to sdmc:/fnv_native/.
// Copy port.txt back and run `python3 tests/compare.py build/oracle32.txt port.txt` to compare with the 32-bit oracle.
#include <cstdio>
#include <sys/stat.h>

int fnv_unit_main();
int port_vectors_main();

int main()
{
    mkdir("sdmc:/fnv_native", 0777);
    std::freopen("sdmc:/fnv_native/unit.txt", "w", stdout);
    int rc = fnv_unit_main();
    std::fflush(stdout);
    std::freopen("sdmc:/fnv_native/port.txt", "w", stdout);
    port_vectors_main();
    std::fflush(stdout);
    std::fclose(stdout);
    return rc;
}
