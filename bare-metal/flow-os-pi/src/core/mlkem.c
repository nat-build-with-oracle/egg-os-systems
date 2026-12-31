// ML-KEM-768 for ssh.c, from mlkem-native: all of it in this one file, but only the part that a server needs.
#define MLK_CONFIG_PARAMETER_SET 768
#define MLK_CONFIG_NO_KEYPAIR_API
#define MLK_CONFIG_NO_DECAPS_API
#define MLK_CONFIG_NO_RANDOMIZED_API
#define MLK_CONFIG_SERIAL_FIPS202_ONLY
#pragma GCC diagnostic ignored "-Wframe-larger-than="        // it needs 15 KB of stack. The shell of remote.cpp has 32
#include "mlkem_native.c"
