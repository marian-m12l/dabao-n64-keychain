#include "bao.h"
#include "hardware/aes.h"
#include "hardware/bio.h"
#include "hardware/trng.h"

#define BIO_CORE (0)
#define JOYBUS_DATA_PIN (2)

static const uint8_t bio_joybus_program[] = {
#embed "joybus_bio.bin"
};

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

    do {

        // TODO Use interrupts
        while (!(bio_event_status() & 0x20)) {}
        bio_event_clear(0x20);

        // Read input counter from FIFO0 (DEBUG)
        //mini_printf("input words: %d\r\n", bio_fifo_level(0));

        // Read input bytes from FIFO0
        // FIXME Contains the STOP bit (high) in MSB --> only 31 useful bits !!
        while (bio_fifo_level(0) > 0) {
            uint32_t input = bio_pop_fifo0();
            input >>= 1;
            uint32_t output = 0xffffffff;
            switch (input) {
                case 0x00:
                case 0xff:
                    output = 0x05000200;
                    bio_push_fifo1(0x05000200);
                    break;
                case 0x01: {
                    int rc = trng_generate(&output, 1);
                    bio_push_fifo1(output);
                    break;
                }
            }
            mini_printf("input: 0x%08x output: 0x%08x\r\n", input, output);
        }

        // Write output bytes to FIFO1
        //bio_push_fifo1(0x12345678);

        // Read echoed bytes from FIFO2
        /*while (bio_fifo_level(2) < 1) {}
        uint32_t output = bio_pop_fifo2();
        mini_printf("output: 0x%08x\r\n", output);*/

        /*uint32_t x6[32];
        for (int i=0; i<32; i++) {
            while (bio_fifo_level(2) < 1) {}
            x6[i] = bio_pop_fifo2();
        }
        for (int i=0; i<32; i++) {
            mini_printf("x6: 0x%08x\r\n", x6[i]);
        }*/

    } while (true);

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
