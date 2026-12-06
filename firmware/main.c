#include <string.h>
#include "bao.h"
#include "hardware/aes.h"
#include "hardware/rram.h"
#include "hardware/trng.h"

#include "../shared/joybus.h"


#define KEYSLOT (RRAM_USER_BASE)


static uint8_t aes_key[AES_KEY_256];


static void print_hex(const uint8_t *data, uint32_t len)
{
    for (uint32_t i = 0; i < len; i++)
        mini_printf("%02x", data[i]);
}

static bool is_keyslot_empty(uint8_t* slot) {
    for (int i=0; i<AES_KEY_256; i++) {
        if (slot[i] != 0xff) {
            return false;
        }
    }
    return true;
}

static bool generate_and_store_aes_key() {
    // Generate 8 random words
    int rc = trng_generate((uint32_t*) aes_key, AES_KEY_256/4);
    if (rc == 0) {
        (rram_write_page)(KEYSLOT, aes_key);
    } else {
        rram_erase_page(KEYSLOT);
    }
    return rc;
}

static void load_aes_key() {
    aes_set_key(aes_key, AES_KEY_256);
    memset(aes_key, 0, AES_KEY_256);
}

static uint32_t joybus_handler(uint32_t ilen, uint8_t* in, uint8_t* out) {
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
            bool ok = generate_and_store_aes_key();
            load_aes_key();
            out[0] = ok & 0xff;
            return 1;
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

    // Load or generate AES key
    if (is_keyslot_empty((uint8_t*) KEYSLOT)) {
        mini_printf("Generating new key\r\n");
        bool ok = generate_and_store_aes_key();
        mini_printf("Generate key: %s\r\n", (ok == 0) ? "OK" : "FAIL");
        if (ok == 0) {
            for (int i = 0; i < 8; i++)
                mini_printf("  [%d] 0x%08x\r\n", i, ((uint32_t*) aes_key)[i]);
        }
    } else {
        mini_printf("Loading existing key @ 0x%08x\r\n", KEYSLOT);
        memcpy(aes_key, (uint8_t*) KEYSLOT, AES_KEY_256);
        for (int i = 0; i < 8; i++)
            mini_printf("  [%d] 0x%08x\r\n", i, ((uint32_t*) aes_key)[i]);
    }
    load_aes_key();

    bio_joybus_init(joybus_handler);

    while (1) {
        __asm__ volatile ("wfi");
    }
}
