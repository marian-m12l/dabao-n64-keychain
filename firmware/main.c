#include "bao.h"
#include "hardware/aes.h"
#include "hardware/trng.h"

#include "../shared/joybus.h"


static void print_hex(const uint8_t *data, uint32_t len)
{
    for (uint32_t i = 0; i < len; i++)
        mini_printf("%02x", data[i]);
}

static uint32_t joybus_callback(uint32_t ilen, uint8_t* in, uint8_t* out) {
    // MSB is command
    uint8_t cmd = in[0];
    // Parse command and prepare response
    switch (cmd) {
        case JOYBUS_COMMAND_ID_IDENTIFY:
        case JOYBUS_COMMAND_ID_RESET:
            out[0] = 0xda;
            out[1] = 0xba;
            out[2] = 0x00;
            return 3;
        case JOYBUS_COMMAND_ID_KEYCHAIN_INIT: {
            // TODO Generate key ? Erase key ?
            uint32_t output;
            int rc = trng_generate(&output, 1);
            ((uint32_t*) out)[0] = __builtin_bswap32(output);
            return 4;
        }
        case JOYBUS_COMMAND_ID_KEYCHAIN_CIPHER: {
            aes_encrypt(&in[1], out, ilen-1);
            return ilen-1;
        }
        case JOYBUS_COMMAND_ID_KEYCHAIN_DECIPHER: {
            aes_decrypt(&in[1], out, ilen-1);
            return ilen-1;
        }
    }
    return 0;
}


int main(void)
{
    bao_init();

    mini_printf("\r\nN64 Keychain - Dabao Hackaton\r\n\r\n");

    trng_init();

    // Generate 8 random words
    uint32_t rng[8];
    int rc = trng_generate(rng, 8);
    mini_printf("Generate 8 words: %s\r\n", (rc == 0) ? "OK" : "FAIL");
    if (rc == 0) {
        for (int i = 0; i < 8; i++)
            mini_printf("  [%d] 0x%08x\r\n", i, rng[i]);
    }

    // TODO Should store generated key (+ some metadata) into RRAM data slot ? slot 0 == [0x603E_0000 – 0x603E_001C]
    // Setup AES-256 key
    uint8_t* key = (uint8_t*) rng;
    aes_set_key(key, AES_KEY_256);

    joybus_init(joybus_callback);

    while (1) {
        __asm__ volatile ("wfi");
    }
}
