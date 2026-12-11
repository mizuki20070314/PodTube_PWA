/*
 * Link-time self test (make linktest). armv6 has no integer divide instruction,
 * so clang calls the libgcc helpers __udivsi3, __divsi3, __umodsi3, __modsi3,
 * __udivdi3, __divdi3, __umoddi3 and __moddi3. Linking this file with the app's
 * flags must bind all eight to /usr/lib/libgcc_s.1.dylib.
 *
 * No libc calls: only the division operators on values that are not constants.
 */

int main(int argc, char **argv)
{
    volatile unsigned int a = 1000u + (unsigned int)argc;
    volatile int b = -7 * argc;
    volatile unsigned long long c = 123456789ull + (unsigned long long)argc;
    volatile long long d = -98765LL * argc;

    unsigned int ur = a / (unsigned int)(argc + 2) + a % (unsigned int)(argc + 2);
    int sr = b / (argc + 1) + b % (argc + 1);
    unsigned long long uq = c / (unsigned long long)(argc + 3) + c % (unsigned long long)(argc + 3);
    long long sq = d / (long long)(argc + 3) + d % (long long)(argc + 3);

    return (int)((ur + (unsigned int)sr + (unsigned int)uq + (unsigned int)sq) & 0x7f) + (argv != 0 ? 0 : 1);
}
