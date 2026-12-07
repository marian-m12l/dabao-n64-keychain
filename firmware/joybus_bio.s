# Joybus device program

# RX
init:
    # FIXME Toggle debug pin when sampling starts?
    addi    x2, x0, 8       # Bit mask for pin 3 (data pin)
    addi    x26, x2, 0      # GPIO mask = pin 3
    addi    x24, x2, 0      # Pin 3 = output

    addi    x2, x0, 4       # Bit mask for pin 2 (data pin)
    addi    x26, x2, 0      # GPIO mask = pin 2
    addi    x25, x2, 0      # Pin 2 = input
    addi    x14, x0, 0      # Reset result
    addi    x5, x0, 0       # Reset bit counter

wait_falling_edge:          # Wait for falling edge (first bit)
    and     x8, x2, x21     # Read pin 2
    bnez    x8, wait_falling_edge

sample_pin:
    # FIXME Toggle debug pin when sampling starts?
    addi    x2, x0, 8       # Bit mask for pin 3 (data pin)
    addi    x26, x2, 0      # GPIO mask = pin 3
    addi    x21, x2, 0      # Set pin 3 HIGH
    addi    x2, x0, 4       # Bit mask for pin 2 (data pin)
    addi    x26, x2, 0      # GPIO mask = pin 2


    addi    x5, x5, 1       # Increment bit counter
    slli    x14, x14, 1     # Shift result left
    # FIXME High bits are missed occasionally --> need a faster quantum ?
    # Wait for 4 quantums: min ~1.5us, max ~2us
    addi    x20, x0, 0      # Wait for quantum (.5 us)
    addi    x20, x0, 0      # Wait for quantum (.5 us)
    addi    x20, x0, 0      # Wait for quantum (.5 us)
    addi    x20, x0, 0      # Wait for quantum (.5 us)
    
    # FIXME Toggle debug pin when sampling happens?
    addi    x2, x0, 8       # Bit mask for pin 3 (data pin)
    addi    x26, x2, 0      # GPIO mask = pin 3
    addi    x21, x0, 0      # Set pin 3 LOW
    addi    x2, x0, 4       # Bit mask for pin 2 (data pin)
    addi    x26, x2, 0      # GPIO mask = pin 2
    
    and     x8, x2, x21     # Read pin 2
    srli    x8, x8, 2       # Shift sampled bit into place (LSB)
    or      x14, x8, x14    # OR into the result
    addi    x4, x0, 31      # Bitmask lower 5 bits
    and     x7, x5, x4      # Check if any bit in range [0-4] is set
    bnez    x7, skip        # Push and reset x14 every 32 bits
    addi    x16, x14, 0     # Push result into FIFO0
    addi    x14, x0, 0      # Reset result
skip:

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
    addi    x16, x14, 0     # Push result into FIFO0 FIXME Only if counter%32 > 0 ??
    addi    x17, x5, 0      # Push counter into FIFO1
    addi    x28, x0, 32     # Notify host

# TX
    addi    x6, x19, 0      # Read length from FIFO3 (blocking)
    add     x3, x0, x6      # Set bit count from FIFO
    addi    x5, x0, 0       # Reset bit counter from FIFO

    beqz    x3, init        # Skip TX if empty response

    #li      x4, 0x80000000  # Bit mask for MSB
    addi    x4, x0, 1
    slli    x4, x4, 31

    addi    x20, x0, 0      # Wait for quantum (.5 us)
    addi    x24, x2, 0      # Pin 2 = output
output_next_bit:
    addi    x11, x0, 31     # Bitmask lower 5 bits
    and     x7, x5, x11     # Check if any bit in range [0-4] is set
    bnez    x7, nopull      # Pull FIFO2 every 32 bits
    addi    x6, x18, 0      # Read from FIFO2 (blocking)
nopull:
    addi    x21, x0, 0      # Set pin 2 LOW
    addi    x20, x0, 0      # Wait for quantum (.5 us)
    addi    x20, x0, 0      # Wait for quantum (.5 us)
    and     x8, x6, x4      # Mask next bit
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
    addi    x5, x5, 1       # Increment bit counter
    addi    x3, x3, -1      # Decrement bit count
    bnez    x3, output_next_bit # Loop for next bit

done:
    # Output STOP bit
    addi    x21, x0, 0      # Set pin 2 LOW
    addi    x20, x0, 0      # Wait for quantum (.5 us)
    addi    x20, x0, 0      # Wait for quantum (.5 us)
    addi    x21, x2, 0      # Set pin 2 HIGH
    j init                  # Listen to incoming commands again

loop:
    jal   x0, loop      # loop
