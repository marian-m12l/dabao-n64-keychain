#include <string.h>
#include "bao.h"
#include "hardware/aes.h"
#include "hardware/rram.h"
#include "hardware/trng.h"

#include "../shared/joybus.h"


#define KEYSLOT (RRAM_USER_BASE)


static uint8_t aes_key[AES_KEY_256];
static uint8_t key_id;
static volatile uint8_t renew_key;
static volatile bool erase_key;


static bool is_keyslot_empty(uint8_t* slot) {
    for (int i=0; i<AES_KEY_256; i++) {
        if (slot[i] != 0xff) {
            return false;
        }
    }
    return true;
}

static bool generate_and_store_aes_key(uint8_t key_id) {
    // Generate 8 random words
    int rc = trng_generate((uint32_t*) aes_key, AES_KEY_256/4);
    if (rc == 0) {
        aes_key[0] = key_id;
        (rram_write_page)(KEYSLOT, aes_key);
    } else {
        rram_erase_page(KEYSLOT);
    }
    return rc;
}

static void load_aes_key() {
    aes_set_key(aes_key, AES_KEY_256);
    key_id = aes_key[0];
    memset(aes_key, 0, AES_KEY_256);
}

static bool erase_aes_key() {
    memset(aes_key, 0, AES_KEY_256);
    aes_set_key(aes_key, AES_KEY_256);
    int rc = rram_erase_page(KEYSLOT);
    key_id = 0;
    return rc;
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
            out[2] = key_id;
            return 3;
        case JOYBUS_COMMAND_ID_KEYCHAIN_INIT: {
            // Async operation. N64 must poll IDENTIFY command until key_id is updated
            renew_key = in[1];
            out[0] = 0x00;
            return 1;
        }
        case JOYBUS_COMMAND_ID_KEYCHAIN_ERASE: {
            // Async operation. N64 must poll IDENTIFY command until key_id is cleared
            erase_key = true;
            out[0] = 0x00;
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

    // Load AES key
    if (!is_keyslot_empty((uint8_t*) KEYSLOT)) {
        mini_printf("Loading existing key @ 0x%08x\r\n", KEYSLOT);
        memcpy(aes_key, (uint8_t*) KEYSLOT, AES_KEY_256);
        for (int i = 0; i < 8; i++)
            mini_printf("  [%d] 0x%08x\r\n", i, ((uint32_t*) aes_key)[i]);
    }
    load_aes_key();

    bio_joybus_init(joybus_handler);

    while (1) {
        if (renew_key != 0) {
            generate_and_store_aes_key(renew_key);
            load_aes_key();
            renew_key = 0;
        }
        if (erase_key) {
            erase_aes_key();
            erase_key = false;
        }
    }
}
