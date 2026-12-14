// F-9 test helper (not a ctest itself): exercises read_secret_line
// once, writes the entered secret to the file named by argv[1] (so the
// PTY scenario can verify the value without the secret ever being
// printed), then does one PLAIN getline so the scenario can prove the
// terminal's echo was restored (the second line must echo normally).
#include <cstdio>
#include <fstream>
#include <iostream>
#include <string>

#include "util/platform.hpp"

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: test_secret_prompt <outfile>\n");
        return 2;
    }
    auto secret = tv::read_secret_line("Password: ");
    {
        std::ofstream out(argv[1], std::ios::binary | std::ios::trunc);
        out << secret.value_or("");
    }
    std::string visible;
    std::getline(std::cin, visible);
    std::cout << "DONE\n" << std::flush;
    return 0;
}
