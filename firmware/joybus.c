#include "../shared/joybus.h"

#include "bao.h"
#include "hardware/bio.h"
#include "hardware/irq.h"


static const uint8_t bio_joybus_program[] = {
#embed "joybus_bio.bin"
};

static bio_joybus_handler_t joybus_handler;

static uint8_t joybus_command[MAX_PAYLOAD_LEN];
static uint8_t joybus_response[MAX_PAYLOAD_LEN];

static void print_hex(const uint8_t *data, uint32_t len) {
    for (uint32_t i = 0; i < len; i++)
        mini_printf("%02x", data[i]);
}

static void fifo0_to_buffer(int ilength) {
    // TODO Make sure level matches ilength
    int level = bio_fifo_level(0);

    int last = level-1;
    for (int i=0; i<last; i++) {
        ((uint32_t*) joybus_command)[i] = __builtin_bswap32(bio_pop_fifo0());
    }

    uint32_t lastword = bio_pop_fifo0();
    lastword >>= 1; // Drop stop bit from last word in FIFO0
    int bits = (ilength*8) % 32;
    if (bits == 0) {
        ((uint32_t*) joybus_command)[last] = __builtin_bswap32(lastword);
    } else {
        joybus_command[last*4] = (lastword >> (bits-8)) & 0xff;
        if (bits >= 16) joybus_command[last*4+1] = (lastword >> (bits-16)) & 0xff;
        if (bits >= 24) joybus_command[last*4+2] = (lastword >> (bits-24)) & 0xff;
    }
}

static void buffer_to_fifo2(int olength) {
    int words = 1 + ((olength-1)/4);

    int last = words-1;
    for (int i=0; i<last; i++) {
        bio_push_fifo2(__builtin_bswap32(((uint32_t*) joybus_response)[i]));
    }

    int bits = (olength*8) % 32;
    if (bits == 0) {
        bio_push_fifo2(__builtin_bswap32(((uint32_t*) joybus_response)[last]));
    } else {
        uint32_t lastword = joybus_response[last*4] << 24;
        if (bits >= 16) lastword |= joybus_response[last*4+1] << 16;
        if (bits >= 24) lastword |= joybus_response[last*4+2] << 8;
        bio_push_fifo2(lastword);
    }
}

static void on_bio(uint32_t ev) {
    (void)ev;
    if (bio_event_status() & 0x20) {
        bio_event_clear(0x20);
        
        // Read counter from FIFO1
        uint32_t bitlength = bio_pop_fifo1();
        uint32_t ilength = (bitlength-1)/8;

        // Pop FIFO0 into command buffer
        fifo0_to_buffer(ilength);

        uint32_t olength = 0;
        if (joybus_handler) {
            olength = joybus_handler(ilength, joybus_command, joybus_response);
        }

        // Push payload length on FIFO3
        // TODO BIO program should handle empty responses
        bio_push_fifo3(olength*8);

        // Push response buffer on FIFO2
        buffer_to_fifo2(olength);

        mini_printf("IN(%d):\r\n", ilength); print_hex(joybus_command, ilength); mini_printf("\r\n");
        mini_printf("OUT(%d):\r\n", olength); print_hex(joybus_response, olength); mini_printf("\r\n");
    }
}

void bio_joybus_init(bio_joybus_handler_t handler) {
    joybus_handler = handler;

    bio_init(FCLK_HZ);  // 700 MHz
    bio_load_code_words(BIO_CORE, (uint32_t*) bio_joybus_program, sizeof(bio_joybus_program) / 4);
    bio_map_pin(JOYBUS_DATA_PIN);
    bio_map_pin(3); // FIXME Debug pin
    bio_set_divider(BIO_CORE, 350, 0);  // 2MHz
    bio_start_cores(1 << BIO_CORE);

    BIO_SFR_IRQMASK_0 = 0x20;
    irq_init();
    irq_set_handler(IRQ_ARRAY10, on_bio);
    irq_enable_events(IRQ_ARRAY10, 1u << 3);

    mini_printf("BIO core 0 running joybus program.\r\n");
}
