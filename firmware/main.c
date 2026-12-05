#include <string.h>
#include "bao.h"
#include "hardware/aes.h"
#include "hardware/bio.h"
#include "hardware/trng.h"

#define BIO_CORE (0)
#define JOYBUS_DATA_PIN (2)
#define MAX_PAYLOAD_LEN (36)

static const uint8_t bio_joybus_program[] = {
#embed "joybus_bio.bin"
};

static uint8_t joybus_command[MAX_PAYLOAD_LEN];
static uint8_t joybus_response[MAX_PAYLOAD_LEN];


static void print_hex(const uint8_t *data, uint32_t len)
{
    for (uint32_t i = 0; i < len; i++)
        mini_printf("%02x", data[i]);
}

/*static void on_bio(uint32_t ev)
{
    (void)ev;
    if (bio_event_status() & 0x20) {
        bio_event_clear(0x20);

    }
}*/

int main(void)
{
    bao_init();

    mini_printf("\r\nN64 Keychain - Dabao Hackaton\r\n\r\n");

    trng_init();

    bio_init(FCLK_HZ);  // 700 MHz
    bio_load_code_words(BIO_CORE, (uint32_t*) bio_joybus_program, sizeof(bio_joybus_program) / 4);
    bio_map_pin(JOYBUS_DATA_PIN);
    bio_set_divider(BIO_CORE, 350, 0);  // 2MHz
    //bio_set_extclk(BIO_CORE, 2);  // Configure quantum on pin 2 --> will block until rising edge
    bio_start_cores(1 << BIO_CORE);

    mini_printf("BIO core 0 running. Waiting for event.\r\n");

    while (true) {

        // TODO Use interrupts
        while (!(bio_event_status() & 0x20)) {}
        bio_event_clear(0x20);

        // TODO Read command in an array of uint8_t
        // TODO Write response from an array of uint8_t

        // TODO Support 32 bytes payloads ? --> command is 33 bytes total !

        // Read counter from FIFO1
        uint32_t ilength = bio_pop_fifo1();

        // TODO Pop all words in FIFO0
        int level = bio_fifo_level(0);
        // TODO Make sure level matches ilength
        uint32_t fifo0[9];
        int i = 0;
        while (bio_fifo_level(0) > 0) {
            fifo0[i++] = bio_pop_fifo0();
        }
        // Drop stop bit from last word in FIFO0
        fifo0[i-1] >>= 1;

        /*for (int j=0; j<i; j+=4) {
            joybus_command[j] = (fifo0[j] >> 24) & 0xff;
            joybus_command[j+1] = (fifo0[j] >> 16) & 0xff;
            joybus_command[j+2] = (fifo0[j] >> 8) & 0xff;
            joybus_command[j+3] = fifo0[j] & 0xff;
        }*/

        for (int j=0; j<i-1; j++) {
            ((uint32_t*) joybus_command)[j] = __builtin_bswap32(fifo0[j]);
        }
        int bits = (ilength-1) % 32;
        if (bits == 0) {
            ((uint32_t*) joybus_command)[i-1] = __builtin_bswap32(fifo0[i-1]);
        } else {
            joybus_command[(i-1)*4] = (fifo0[i-1] >> (bits-8)) & 0xff;
            if (bits >= 16) joybus_command[(i-1)*4+1] = (fifo0[i-1] >> (bits-16)) & 0xff;
            if (bits >= 24) joybus_command[(i-1)*4+2] = (fifo0[i-1] >> (bits-24)) & 0xff;
        }


        // FIXME Read all words at once based on length ??
        // Read data from FIFO0
        //uint32_t input = bio_pop_fifo0();
        //mini_printf("input=0x%08x\r\n", input);
        // FIXME Need to drop STOP bit on last word only ??
        //input >>= 1;

        // Dump FIFO0
        /*uint32_t fifo0[9];
        int i = 0;
        while (bio_fifo_level(0) > 0) {
            fifo0[i++] = bio_pop_fifo0();
        }
        // Drop stop bit from last word in FIFO0
        fifo0[i-1] >>= 1;*/

        uint32_t input = fifo0[0];

        // TODO Command == MSB
        // TODO Extract useful bytes only ??
        //uint8_t* bytes = (uint8_t*) fifo0;
        //int bitcount = (ilength - 1) % 32;
        int bitshift0 = ilength > 32 ? 24 : (ilength - 1 - 8);
        uint8_t cmd = joybus_command[0];    //(input >> bitshift0) & 0xff;
        
        // Parse command and prepare response
        memset(joybus_response, 0xff, sizeof(joybus_response));
        uint32_t output = 0xffffffff;
        uint32_t olength = 0;
        switch (cmd) {
            case 0x00:
            case 0xff:
                output = 0xdaba0000;
                joybus_response[0] = 0xda;
                joybus_response[1] = 0xba;
                joybus_response[2] = 0x00;
                olength = 3;
                break;
            case 0xda: {
                // TODO Generate key
                int rc = trng_generate(&output, 1);
                ((uint32_t*) joybus_response)[0] = __builtin_bswap32(output);
                olength = 4;
                break;
            }
            case 0xba: {
                // TODO output ciphered data
                output = fifo0[1];
                ((uint32_t*) joybus_response)[0] = __builtin_bswap32(input);
                ((uint32_t*) joybus_response)[1] = __builtin_bswap32(output);
                //bio_push_fifo2(input);
                olength = 8;
                break;
            }
        }
        //mini_printf("olength=%d\r\n", olength);
        //mini_printf("output=0x%08x\r\n", output);

        // Push payload length on FIFO3
        bio_push_fifo3(olength*8);

        // FIXME Push all words
        // Push payload data on FIFO2
        // TODO Swap words + handle incomplete words !!
        // --> byte array to words (joybus_response)

        int words = 1 + ((olength-1)/4);
        for (int j=0; j<words-1; j++) {
            bio_push_fifo2(__builtin_bswap32(((uint32_t*) joybus_response)[j]));
        }
        bits = (olength*8) % 32;
        if (bits == 0) {
            bio_push_fifo2(__builtin_bswap32(((uint32_t*) joybus_response)[words-1]));
        } else {
            uint32_t word = joybus_response[(words-1)*4] << 24;
            if (bits >= 16) word |= joybus_response[(words-1)*4+1] << 16;
            if (bits >= 24) word |= joybus_response[(words-1)*4+2] << 8;
            bio_push_fifo2(word);
        }

        //bio_push_fifo2(output);

        // Clear FIFO0
        //BIO_SFR_FIFO_CLR = 0x1;
        mini_printf("input: 0x%08x ilength=%d cmd=0x%02x output: 0x%08x olength=%d level=%d\r\n", input, ilength, cmd, output, olength, level);

        // Dump FIFO0
        for (int j=0; j<i; j++) {
            mini_printf("fifo0[%d]: 0x%08x\r\n", j, fifo0[j]);
        }

        for (int j=0; j<ilength/8; j++) {
            mini_printf("bytes[%d]: 0x%02x\r\n", j, joybus_command[j]);
        }
    }

    // TODO Generate new key if needed / on-demand
    // TODO Listen to N64 Joybus commands: Reset / Id / NewKey / Cipher / Decipher / Sign?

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

    #define LENGTH (64)
    char* plain = "0123456789ABCDEFGHIJKLMNOPQRSTU_0123456789ABCDEFGHIJKLMNOPQRSTU";

    // TODO Handle padding ? block size 16 bytes ?
    // TODO Or use a streaming mode?

    uint8_t cipher[LENGTH];
    uint8_t decrypted[LENGTH];

    mini_printf("Key:       "); print_hex(key, AES_KEY_256); mini_printf("\r\n");
    mini_printf("Plaintext: "); print_hex(plain, LENGTH); mini_printf("\r\n");

    // TODO AES CBC with IV ?
    // aes_set_iv(...);
    // aes_encrypt_mode(AES_MODE_CBC, plain, buf, 32);
    // aes_decrypt_mode(AES_MODE_CBC, buf, back, 32);


/* Block cipher modes, the opt_mode field of the AES OPT register
#define AES_MODE_ECB    0
#define AES_MODE_CBC    1
#define AES_MODE_CTR    2
#define AES_MODE_OFB    3
#define AES_MODE_CFB    4
*/

    aes_set_key(key, AES_KEY_256);
    aes_encrypt(plain, cipher, LENGTH);
    mini_printf("Cipher:    "); print_hex(cipher, LENGTH); mini_printf("\r\n");

    aes_decrypt(cipher, decrypted, LENGTH);
    mini_printf("Decrypted: "); print_hex(decrypted, LENGTH); mini_printf("\r\n");

    mini_printf((char*)decrypted); mini_printf("\r\n");

    while (1) {
        __asm__ volatile ("wfi");
    }
}
