#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"

/* 只接受 0～1000000000，避免 atoi 的非法输入和溢出问题。 */
static int
parse_number(const char *s, int *value)
{
    unsigned int n = 0;

    if(*s == '\0')
        return -1;

    while(*s){
        if(*s < '0' || *s > '9')
            return -1;

        unsigned int digit = *s - '0';

        if(n > (1000000000U - digit) / 10U)
            return -1;

        n = n * 10U + digit;
        s++;
    }

    *value = (int)n;
    return 0;
}

int
main(int argc, char **argv)
{
    int a, b;

    if(argc != 3 ||
       parse_number(argv[1], &a) < 0 ||
       parse_number(argv[2], &b) < 0){
        fprintf(2, "usage: amp a b (each: 0..1000000000)\n");
        exit(1);
    }

    int result = amp_add(a, b);

    if(result < 0){
        fprintf(2, "amp: request failed (busy, timeout or invalid response)\n");
        exit(1);
    }

    printf("result=%d\n", result);
    exit(0);
}