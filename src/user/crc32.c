#include "help.h"
#include "sys.h"

void main(int argc, char **argv)
{
    int files[CRC_MAX_FILES];
    unsigned values[CRC_MAX_FILES];
    if (argc < 2 || argc > CRC_MAX_FILES+1) {
        fprintf(STDERR, "usage: crc32 FILE [FILE ...] (1 to 4 files)\n");
        sys_exit(2);
    }
    for (int i = 1; i < argc; i++)
        files[i-1] = sys_open(argv[i], OPEN_READ);
    if (filecrc(files, values, argc-1) < 0) {
        fprintf(STDERR, "crc32: cannot read files\n");
        sys_exit(1);
    }
    for (int i = 1; i < argc; ++i) {
        char hex[9];
        for (int j = 0; j < 8; ++j)
            hex[j] = "0123456789abcdef"[(values[i-1] >> (28-4*j)) & 15];
        hex[8] = 0;
        fprintf(STDOUT, "%s  %s\n", hex, argv[i]);
    }
    sys_exit(0);
}
