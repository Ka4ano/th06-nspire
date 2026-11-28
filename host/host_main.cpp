#include <cstdio>

int th06_main(int argc, char **argv);

int main(int argc, char **argv)
{
    std::printf("[sim] entering game\n");
    std::fflush(stdout);
    int result = th06_main(argc, argv);
    std::printf("[sim] game returned %d\n", result);
    return result;
}
