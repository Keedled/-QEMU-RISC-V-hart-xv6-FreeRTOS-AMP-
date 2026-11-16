#ifndef AMP_SHARED_H
#define AMP_SHARED_H

#define AMP_SHARED_BASE 0x89000000UL

#define AMP_IDLE        0U
#define AMP_REQUEST     1U
#define AMP_RESPONSE    2U

struct amp_message {
    unsigned int state;
    unsigned int sequence;
    unsigned int a;
    unsigned int b;
    unsigned int result;
    unsigned int worker_hart;
};

_Static_assert(sizeof(unsigned int) == 4,
               "unsigned int must be 32-bit");
_Static_assert(sizeof(struct amp_message) == 24,
               "unexpected message layout");

#define AMP_MESSAGE \
    ((struct amp_message *)AMP_SHARED_BASE)

#endif