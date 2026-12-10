#ifndef LINK_H
#define LINK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* once at boot, after store_init; false = link can never come up */
bool link_init(void);
/* false = not sent; caller keeps the frame */
bool link_send(const uint8_t* buf, size_t len);
/* bytes of one received datagram, 0 = nothing before timeout */
size_t link_recv(uint8_t* buf, size_t cap, uint32_t timeout_ms);

#endif
