#include <zenc_main.hpp>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char* lastSeparator(const char* path)
{
    const char* last = strrchr(path, '/');
#ifdef _WIN32
    const char* back = strrchr(path, '\\');
    if (back != nullptr && (last == nullptr || back > last))
    {
        last = back;
    }
#endif
    return last;
}

extern const zvm::NativeEntry gZprismaNatives[];
extern const size_t gZprismaNativesCount;

static void exportScriptDirectory(int argc, char** argv)
{
    static char value[4096];
    for (int i = 2; i < argc; ++i)
    {
        if (strcmp(argv[i], "--lib") == 0 || strcmp(argv[i], "--part") == 0 ||
                strcmp(argv[i], "--budget") == 0)
        {
            ++i;
            continue;
        }
        if (argv[i][0] == '-')
        {
            continue;
        }
        const char* last = lastSeparator(argv[i]);
        size_t length = last != nullptr ? static_cast<size_t>(last - argv[i]) : 0;
        if (length == 0)
        {
            snprintf(value, sizeof(value), "PRISMA_CS_DIR=.");
        }
        else
        {
            snprintf(value, sizeof(value), "PRISMA_CS_DIR=%.*s", static_cast<int>(length), argv[i]);
        }
        putenv(value);
        return;
    }
}

int main(int argc, char** argv)
{
    if (argc > 1 && strcmp(argv[1], "run") == 0)
    {
        exportScriptDirectory(argc, argv);
    }
    return zencMain(argc, argv, gZprismaNatives, gZprismaNativesCount);
}
