# Joybus device program

init:
    addi    x2, x0, 4       # Bit mask for pin 2 (data pin)
    addi    x26, x2, 0      # GPIO mask = pin 2
    addi    x25, x2, 0      # Pin 2 = input
    addi    x14, x0, 0      # Reset result
    addi    x5, x0, 32      # Reset bit counter

wait_falling_edge:          # Wait for falling edge (first bit)
    and     x8, x2, x21     # Read pin 2
    bnez    x8, wait_falling_edge

sample_pin:
    addi    x5, x5, -1      # Decrement bit counter
    bnez    x5, skip        # Push and reset x14 every 32 bits
    addi    x16, x14, 0     # Push result into FIFO0
    addi    x14, x0, 0      # Reset result
skip:
    slli    x14, x14, 1     # Shift result left
    addi    x20, x0, 0      # Wait for quantum (.5 us)
    addi    x20, x0, 0      # Wait for quantum (.5 us)
    addi    x20, x0, 0      # Wait for quantum (.5 us)
    and     x8, x2, x21     # Read pin 2
    srli    x8, x8, 2       # Shift sampled bit into place (LSB)
    or      x14, x8, x14    # OR into the result

wait_rising_edge:           # Wait for rising edge, if needed
    and     x8, x2, x21     # Read pin 2
    beqz    x8, wait_rising_edge

    addi    x3, x0, 10
wait_falling_edge_or_timeout:   # Wait for falling edge (next bit) or timeout
    addi    x20, x0, 0      # Wait for quantum (.5 us)
    addi    x3, x3, -1      # Decrement timeout counter
    beqz    x3, timeout     # Timeout: end of transmission
    and     x8, x2, x21     # Read pin 2
    bnez    x8, wait_falling_edge_or_timeout
    j       sample_pin

timeout:
    addi    x16, x14, 0     # Push result into FIFO0
    addi    x28, x0, 32     # Notify host

# TODO Loop while data in fifo ? Let host control TX ? Use another BIO core for TX ??
    addi    x6, x17, 0      # Read from FIFO1 (blocking)
    #addi    x18, x6, 0      # Write to to FIFO2 for (DEBUG)

    # TODO First word in FIFO should give the bit count ?
    addi    x5, x0, 32      # Reset bit counter

    #li      x4, 0x80000000  # Bit mask for MSB
    addi    x4, x0, 1
    slli    x4, x4, 31

    addi    x20, x0, 0      # Wait for quantum (.5 us)
    addi    x24, x2, 0      # Pin 2 = output
output_next_bit:
    addi    x21, x0, 0      # Set pin 2 LOW
    addi    x20, x0, 0      # Wait for quantum (.5 us)
    addi    x20, x0, 0      # Wait for quantum (.5 us)
    and     x8, x6, x4      # Mask next bit
    #addi    x18, x8, 0      # Write to to FIFO2 for (DEBUG)
    bnez    x8, output_high
output_low:
    # TODO Low for 3us, High for 1us
    addi    x20, x0, 0      # Wait for quantum (.5 us)
    addi    x20, x0, 0      # Wait for quantum (.5 us)
    addi    x20, x0, 0      # Wait for quantum (.5 us)
    addi    x20, x0, 0      # Wait for quantum (.5 us)
    addi    x21, x2, 0      # Set pin 2 HIGH
    jal     output_low_end
output_high:
    # TODO Low for 1us, High for 3us
    addi    x21, x2, 0      # Set pin 2 HIGH
    addi    x20, x0, 0      # Wait for quantum (.5 us)
    addi    x20, x0, 0      # Wait for quantum (.5 us)
    addi    x20, x0, 0      # Wait for quantum (.5 us)
    addi    x20, x0, 0      # Wait for quantum (.5 us)
output_low_end:
    addi    x20, x0, 0      # Wait for quantum (.5 us)
    addi    x20, x0, 0      # Wait for quantum (.5 us)

    slli    x6, x6, 1       # Shift next bit into MSB
    #addi    x18, x6, 0      # Write to to FIFO2 for (DEBUG)
    addi    x5, x5, -1      # Decrement bit counter
    bnez    x5, output_next_bit # Loop for next bit

done:
    # Output STOP bit
    addi    x21, x0, 0      # Set pin 2 LOW
    addi    x20, x0, 0      # Wait for quantum (.5 us)
    addi    x20, x0, 0      # Wait for quantum (.5 us)
    addi    x21, x2, 0      # Set pin 2 HIGH
    j init                  # Listen to incoming commands

    
    # TODO Probe mid-pulse (after 2 us) for 0 or 1
    # TODO Push bit into word
    # TODO Push words to FIFO (FIFO0 ??) (FIFO is 8 words deep?)
    # TODO Raise IRQ when done (timeout, pin stays HIGH) --> Set custom event on x28 ?
    # TODO Block pulling FIFO (FIFO1 ??) for output data
    # TODO Drive pin for 0/1 pulses
    # TODO Loop to beginning

loop:
    jal   x0, loop      # loop
