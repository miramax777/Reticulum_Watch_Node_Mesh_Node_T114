/* Keep the vendor SoftDevice, RAM and vector-table layout. */
INCLUDE nrf52840_s140_v6.ld
/* Below InternalFS (0xED000, Bluefruit bonds): the ring log of the node (30 Nov 2026:
   received LXMF messages, later contacts; t114/ring.h) in 13 sectors of 4 KB at 0xDE000,
   then the identity and outgoing queue in two 4 KB banks at 0xEB000. The ring took over
   the inbox banks of step 3c (0xE9000); the application must end below 0xDE000. */
__ring_start = 0xDE000;
__queue_start = 0xEB000;
ASSERT(LOADADDR(.data) + SIZEOF(.data) <= __ring_start, "application overlaps the ring log")
ASSERT(__ring_start + 13 * 4096 == __queue_start, "ring log must be 13 sectors next to the queue banks")
ASSERT(ORIGIN(FLASH) + LENGTH(FLASH) == __queue_start + 8192, "unexpected T114 flash map")
